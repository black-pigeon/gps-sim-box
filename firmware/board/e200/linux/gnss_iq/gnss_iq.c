// SPDX-License-Identifier: GPL-2.0-only
#include <linux/completion.h>
#include <linux/dma-mapping.h>
#include <linux/dmaengine.h>
#include <linux/fs.h>
#include <linux/iopoll.h>
#include <linux/miscdevice.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/of.h>
#include <linux/platform_device.h>
#include <linux/slab.h>
#include <linux/uaccess.h>

#include "gnss-iq-uapi.h"

#define REG_COMMAND 0
#define REG_STATUS 8
#define REG_FIRST_LO 0
#define REG_FIRST_HI 8
#define CMD_START BIT(31)
#define CMD_CLEAR BIT(30)
#define CMD_RAMP BIT(29)
#define STATUS_OVERFLOW BIT(30)
#define STATUS_GAP BIT(29)
#define STATUS_BAD_LENGTH BIT(28)
#define STATUS_ERRORS (STATUS_OVERFLOW | STATUS_GAP | STATUS_BAD_LENGTH)
#define CAPTURE_TIMEOUT_MS 8000
#define CAPTURE_POLL_MS 10
#define MAX_BYTES (GNSS_IQ_MAX_SAMPLES * 4U)

struct gnss_iq {
    struct miscdevice misc;
    struct device *dev;
    struct dma_chan *chan;
    void __iomem *ctrl;
    void __iomem *meta;
    void *buf;
    dma_addr_t buf_dma;
    atomic_t opened;
    bool poisoned;
};

struct iq_file {
    struct gnss_iq *iq;
    struct mutex lock;
    struct completion done;
    struct gnss_iq_header header;
    dma_cookie_t cookie;
    unsigned long deadline;
    size_t length;
    u32 samples, mode, status;
    bool active, complete;
    int error;
};

static_assert(sizeof(struct gnss_iq_header) == 32);

static int iq_clear(struct gnss_iq *iq)
{
    u32 status;
    int ret;

    writel(CMD_CLEAR, iq->ctrl + REG_COMMAND);
    ret = readl_poll_timeout(iq->ctrl + REG_STATUS, status, !status, 1, 1000);
    writel(0, iq->ctrl + REG_COMMAND);
    return ret;
}

static void iq_abort(struct iq_file *f)
{
    struct gnss_iq *iq = f->iq;
    int ret, clear_ret, flush_ret;

    if (!f->active)
        return;
    ret = dmaengine_terminate_sync(iq->chan);
    clear_ret = iq_clear(iq);
    /* The DMA may accept a few AXIS beats before a length is programmed.
     * Reset it again after the tap is quiet, so none leak into the next arm.
     */
    flush_ret = dmaengine_terminate_sync(iq->chan);
    if (ret || clear_ret || flush_ret) {
        iq->poisoned = true;
        dev_err(iq->dev, "capture recovery failed (%d, %d, %d)\n", ret, clear_ret, flush_ret);
    }
    f->active = false;
}

static void iq_dma_done(void *arg)
{
    struct iq_file *f = arg;

    complete(&f->done);
}

static int iq_arm(struct iq_file *f, const struct gnss_iq_arm *arm)
{
    struct gnss_iq *iq = f->iq;
    struct dma_async_tx_descriptor *desc;
    int ret;

    if (f->samples)
        return -EBUSY;
    if (!arm->samples || arm->samples > GNSS_IQ_MAX_SAMPLES || arm->mode > GNSS_IQ_RAMP)
        return -EINVAL;
    if (iq->poisoned)
        return -EIO;
    ret = iq_clear(iq);
    if (ret)
        return ret;

    desc = dmaengine_prep_slave_single(iq->chan, iq->buf_dma, arm->samples * 4U,
                                      DMA_DEV_TO_MEM, DMA_PREP_INTERRUPT | DMA_CTRL_ACK);
    if (!desc)
        return -EIO;
    desc->callback = iq_dma_done;
    desc->callback_param = f;
    f->cookie = dmaengine_submit(desc);
    ret = dma_submit_error(f->cookie);
    if (ret)
        return ret;

    f->samples = arm->samples;
    f->mode = arm->mode;
    f->length = f->samples * 4U;
    f->deadline = jiffies + msecs_to_jiffies(CAPTURE_TIMEOUT_MS);
    f->active = true;
    dma_async_issue_pending(iq->chan);
    writel(CMD_START | (f->mode == GNSS_IQ_RAMP ? CMD_RAMP : 0) | f->samples,
           iq->ctrl + REG_COMMAND);
    return 0;
}

static int iq_wait(struct iq_file *f)
{
    struct gnss_iq *iq = f->iq;
    u64 first;
    long ret;
    bool complete_dma = false;

    for (;;) {
        f->status = readl(iq->ctrl + REG_STATUS);
        if (f->status & STATUS_ERRORS) {
            ret = f->status & STATUS_OVERFLOW ? -EOVERFLOW :
                  f->status & STATUS_GAP ? -EPIPE : -EINVAL;
            goto fail;
        }
        if (complete_dma || try_wait_for_completion(&f->done))
            break;
        if (time_after_eq(jiffies, f->deadline)) {
            ret = -ETIMEDOUT;
            goto fail;
        }
        ret = wait_for_completion_interruptible_timeout(&f->done,
                                                        msecs_to_jiffies(CAPTURE_POLL_MS));
        if (ret < 0)
            goto fail;
        complete_dma = ret != 0;
    }

    /* Only DONE following the final AXIS handshake freezes the count/tag.
     * Simple S2MM does not report residue through this DMAengine provider.
     */
    f->status = readl(iq->ctrl + REG_STATUS);
    if (f->status != (GNSS_IQ_DONE | f->samples) ||
        dma_async_is_tx_complete(iq->chan, f->cookie, NULL, NULL) != DMA_COMPLETE) {
        ret = -EIO;
        goto fail;
    }
    first = (u64)readl(iq->meta + REG_FIRST_HI) << 32;
    first |= readl(iq->meta + REG_FIRST_LO);
    f->header = (struct gnss_iq_header) {
        .magic = cpu_to_le32(GNSS_IQ_MAGIC), .version = cpu_to_le32(GNSS_IQ_FORMAT_VERSION),
        .mode = cpu_to_le32(f->mode), .rate = cpu_to_le32(GNSS_IQ_RATE),
        .first = cpu_to_le64(first), .samples = cpu_to_le32(f->samples),
        .status = cpu_to_le32(f->status),
    };
    dma_rmb();
    f->active = false;
    f->complete = true;
    return 0;

fail:
    f->error = ret == -ERESTARTSYS ? -EINTR : ret;
    dev_warn(iq->dev, "capture failed (%d), PL status 0x%08x\n", f->error, f->status);
    iq_abort(f);
    return f->error;
}

static long iq_ioctl(struct file *file, unsigned int cmd, unsigned long arg)
{
    struct iq_file *f = file->private_data;
    void __user *ptr = (void __user *)arg;
    struct gnss_iq_arm arm;
    u32 status;
    long ret;

    if (mutex_lock_interruptible(&f->lock))
        return -ERESTARTSYS;
    switch (cmd) {
    case GNSS_IQ_ARM:
        ret = copy_from_user(&arm, ptr, sizeof(arm)) ? -EFAULT : iq_arm(f, &arm);
        break;
    case GNSS_IQ_STATUS:
        status = f->active ? readl(f->iq->ctrl + REG_STATUS) : f->status;
        ret = copy_to_user(ptr, &status, sizeof(status)) ? -EFAULT : 0;
        break;
    default:
        ret = -ENOTTY;
        break;
    }
    mutex_unlock(&f->lock);
    return ret;
}

static ssize_t iq_read(struct file *file, char __user *buf, size_t len, loff_t *pos)
{
    struct iq_file *f = file->private_data;
    loff_t offset;
    ssize_t ret;

    if (len == 0)
        return 0;
    if (mutex_lock_interruptible(&f->lock))
        return -ERESTARTSYS;
    if (!f->complete) {
        ret = f->active ? iq_wait(f) : (f->error ? f->error : -EINVAL);
        if (ret)
            goto out;
    }
    if (*pos < sizeof(f->header)) {
        ret = simple_read_from_buffer(buf, len, pos, &f->header, sizeof(f->header));
    } else {
        offset = *pos - sizeof(f->header);
        ret = simple_read_from_buffer(buf, len, &offset, f->iq->buf, f->length);
        if (ret > 0)
            *pos += ret;
    }
out:
    mutex_unlock(&f->lock);
    return ret;
}

static int iq_open(struct inode *inode, struct file *file)
{
    struct gnss_iq *iq = container_of(file->private_data, struct gnss_iq, misc);
    struct iq_file *f;

    if (atomic_cmpxchg(&iq->opened, 0, 1))
        return -EBUSY;
    f = kzalloc(sizeof(*f), GFP_KERNEL);
    if (!f) {
        atomic_set_release(&iq->opened, 0);
        return -ENOMEM;
    }
    f->iq = iq;
    mutex_init(&f->lock);
    init_completion(&f->done);
    file->private_data = f;
    return nonseekable_open(inode, file);
}

static int iq_release(struct inode *inode, struct file *file)
{
    struct iq_file *f = file->private_data;

    iq_abort(f);
    atomic_set_release(&f->iq->opened, 0);
    kfree(f);
    return 0;
}

static const struct file_operations iq_fops = {
    .owner = THIS_MODULE, .open = iq_open, .release = iq_release,
    .unlocked_ioctl = iq_ioctl, .read = iq_read, .llseek = no_llseek,
};

static int iq_probe(struct platform_device *pdev)
{
    struct device *dev = &pdev->dev;
    struct gnss_iq *iq;
    int ret;

    iq = devm_kzalloc(dev, sizeof(*iq), GFP_KERNEL);
    if (!iq)
        return -ENOMEM;
    iq->dev = dev;
    iq->ctrl = devm_platform_ioremap_resource(pdev, 0);
    if (IS_ERR(iq->ctrl))
        return PTR_ERR(iq->ctrl);
    iq->meta = devm_platform_ioremap_resource(pdev, 1);
    if (IS_ERR(iq->meta))
        return PTR_ERR(iq->meta);
    iq->chan = dma_request_chan(dev, "rx");
    if (IS_ERR(iq->chan))
        return dev_err_probe(dev, PTR_ERR(iq->chan), "request S2MM channel\n");
    iq->buf = dma_alloc_coherent(dmaengine_get_dma_device(iq->chan), MAX_BYTES,
                                 &iq->buf_dma, GFP_KERNEL);
    if (!iq->buf) {
        ret = -ENOMEM;
        goto release_channel;
    }
    iq->misc = (struct miscdevice) {
        .minor = MISC_DYNAMIC_MINOR, .name = "gnss-iq", .fops = &iq_fops,
        .parent = dev, .mode = 0600,
    };
    platform_set_drvdata(pdev, iq);
    ret = misc_register(&iq->misc);
    if (!ret) {
        dev_info(dev, "digital IQ capture ready: %u bytes\n", MAX_BYTES);
        return 0;
    }
    dma_free_coherent(dmaengine_get_dma_device(iq->chan), MAX_BYTES, iq->buf, iq->buf_dma);
release_channel:
    dma_release_channel(iq->chan);
    return ret;
}

static int iq_remove(struct platform_device *pdev)
{
    struct gnss_iq *iq = platform_get_drvdata(pdev);

    misc_deregister(&iq->misc);
    dmaengine_terminate_sync(iq->chan);
    dma_free_coherent(dmaengine_get_dma_device(iq->chan), MAX_BYTES, iq->buf, iq->buf_dma);
    dma_release_channel(iq->chan);
    return 0;
}

static const struct of_device_id iq_of_match[] = {
    { .compatible = "black-pigeon,e200-gnss-iq-v1" }, { }
};
MODULE_DEVICE_TABLE(of, iq_of_match);

static struct platform_driver iq_driver = {
    .probe = iq_probe, .remove = iq_remove,
    .driver = { .name = "gnss-iq", .of_match_table = iq_of_match, .suppress_bind_attrs = true },
};
module_platform_driver(iq_driver);
MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("E200 v4 fixed-length digital IQ capture");
