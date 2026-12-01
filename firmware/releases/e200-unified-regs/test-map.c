/* Exercise the candidate runtime's actual map checks and offset views. */
#include "e200_v3.c"
#include <assert.h>

int main(void)
{
    const size_t page=(size_t)sysconf(_SC_PAGESIZE);
    assert(page>=1024);
    int fd=open("/dev/zero",O_RDWR|O_CLOEXEC);
    assert(fd>=0);
    unsigned char *mem=mmap(NULL,2*page,PROT_READ|PROT_WRITE,MAP_PRIVATE,fd,0);
    assert(close(fd)==0 && mem!=MAP_FAILED);
    assert(!mprotect(mem+page,page,PROT_NONE));
    struct endpoint owner={.fd=-1,.regs=(volatile uint32_t *)(mem+page-4)};
    owner.regs[0]=0x474e000c;
    /* Any attempt to read the ABI or feature registers here is a fault. */
    assert(!unified_id(&owner));
    owner.regs=(volatile uint32_t *)mem;
    owner.regs[E200_REGS_ID/4]=E200_REGS_SHELL_ID;
    owner.regs[E200_REGS_CLOCK_PROFILE/4]=E200_REGS_CLOCK_CAP;
    owner.regs[E200_REGS_FEATURES/4]=E200_REGS_CAPS;
    assert(!unified_id(&owner));
    owner.regs[E200_REGS_VERSION/4]=E200_REGS_ABI;
    assert(unified_id(&owner));
    owner.regs[E200_REGS_FEATURES/4]=E200_REGS_CAPS^1u;
    assert(!unified_id(&owner));
    struct endpoint tx={.fd=-1}, nav={.fd=-1};
    view_endpoint(&tx,&owner,E200_REGS_MAILBOX_TX);
    view_endpoint(&nav,&owner,E200_REGS_SESSION);
    struct trace_endpoints trace={.control={.fd=-1},.data={.fd=-1}};
    view_endpoint(&trace.control,&owner,E200_REGS_TRACE_CONTROL);
    view_endpoint(&trace.data,&owner,E200_REGS_TRACE_DATA);
    tx.regs[0]=0xa5a5a5a5;
    tx.regs[2]=0x80000001;
    nav_arm(&nav,1);
    trace_command(&trace,0x4000);
    owner.regs[0x48/4]=0xfeedcafe;
    owner.regs[0x58/4]=0x750020;
    owner.regs[0x60/4]=0x12345678;
    owner.regs[0x68/4]=0x87654321;
    uint32_t lo=0,hi=0;
    trace_words(&trace,&lo,&hi);
    assert(owner.regs[0x20/4]==0xa5a5a5a5 && owner.regs[0x28/4]==0x80000001);
    assert(owner.regs[0x40/4]==1 && nav_status(&nav)==0xfeedcafe);
    assert(owner.regs[0x50/4]==0x4000 && trace_status(&trace)==0x750020);
    assert(lo==0x12345678 && hi==0x87654321);
    close_endpoint(&tx);
    close_endpoint(&nav);
    assert(owner.regs[0x28/4]==0x80000001);
    assert(!munmap(mem,2*page));
    puts("PASS unified identity, legacy guard and mailbox/session/trace views");
}
