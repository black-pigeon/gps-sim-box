#!/usr/bin/env python3
"""Monitor a directly attached u-blox receiver on a Linux desktop."""
import argparse
import errno
from pathlib import Path
import sys
import termios
import tkinter as tk
from tkinter import ttk

from nmea_serial import NmeaMonitor, SerialPort


def serial_devices():
    paths = [*sorted(Path('/dev/serial/by-id').glob('*')),
             *sorted(Path('/dev').glob('ttyUSB*')),
             *sorted(Path('/dev').glob('ttyACM*'))]
    found = {}
    for path in paths:
        if path.is_char_device():
            found.setdefault(path.resolve(), str(path))
    return list(found.values())


def connection_error(path, exc):
    code = exc.args[0] if exc.args else None
    if code in (errno.EACCES, errno.EPERM):
        return f'无权打开 {path}。请给当前用户串口读取权限后重试。'
    if code in (errno.EAGAIN, errno.EBUSY):
        return f'{path} 正被占用。关闭其它串口程序后重试。'
    if code == errno.ENOENT:
        return f'找不到 {path}。检查 USB 接线后刷新串口列表。'
    if code == errno.ENOTTY:
        return f'{path} 不是可用的串口。'
    return f'串口错误：{exc}'


class Monitor:
    health = {
        'waiting': '等待串口数据',
        'nmea': '实时接收 NMEA',
        'unrecognized': '收到字节，但没有有效 NMEA',
        'stale': '串口数据已超时',
    }
    constellations = {'GP': 'GPS', 'GN': '混合', 'GL': 'GLONASS', 'GA': 'Galileo',
                      'GB': '北斗', 'BD': '北斗', 'GQ': 'QZSS', 'GI': 'NavIC'}

    def __init__(self, root, port=None):
        self.root = root
        self.port = None
        self.receiver = NmeaMonitor()
        self.last_display = None
        root.title('u-blox 串口定位监视器')
        root.geometry('845x570')
        root.minsize(650, 420)
        root.protocol('WM_DELETE_WINDOW', self.close)

        panel = ttk.Frame(root, padding=14)
        panel.pack(fill='both', expand=True)
        toolbar = ttk.Frame(panel)
        toolbar.pack(fill='x')
        ttk.Label(toolbar, text='接收串口').grid(row=0, column=0, padx=(0, 8))
        self.device = ttk.Combobox(toolbar)
        self.device.grid(row=0, column=1, sticky='ew')
        self.device.bind('<Return>', lambda _event: self.connect())
        toolbar.columnconfigure(1, weight=1)
        self.refresh_button = ttk.Button(toolbar, text='刷新', command=self.refresh, width=6)
        self.refresh_button.grid(row=0, column=2, padx=6)
        self.connect_button = ttk.Button(toolbar, text='连接', command=self.connect, width=7)
        self.connect_button.grid(row=0, column=3, padx=(0, 6))
        self.disconnect_button = ttk.Button(toolbar, text='断开', command=self.disconnect, width=7)
        self.disconnect_button.grid(row=0, column=4)

        line = ttk.Frame(panel)
        line.pack(fill='x', pady=(10, 5))
        self.status = ttk.Label(line, text='未连接', font=('TkDefaultFont', 10, 'bold'))
        self.status.pack(side='left')
        self.count = ttk.Label(line, text='9600 · 8N1')
        self.count.pack(side='right')
        self.error = ttk.Label(panel, foreground='#a13517')
        self.error.bind('<Configure>', lambda event: self.error.configure(wraplength=event.width))

        location = self.location = ttk.LabelFrame(panel, text='当前位置', padding=(12, 7))
        location.pack(fill='x', pady=(3, 10))
        self.values = {}
        fields = (('mode', '定位状态'), ('used', '参与解算'), ('lat', '纬度'), ('lon', '经度'),
                  ('msl', '海拔（MSL）'), ('ellipsoid', '椭球高'))
        for index, (key, title) in enumerate(fields):
            row, side = divmod(index, 2)
            ttk.Label(location, text=title).grid(row=row, column=2 * side, sticky='w', pady=2, padx=(0, 12))
            label = self.values[key] = ttk.Label(location, text='—')
            label.grid(row=row, column=2 * side + 1, sticky='w')
        for col in (1, 3):
            location.columnconfigure(col, weight=1, uniform='location')

        tabs = ttk.Notebook(panel)
        tabs.pack(fill='both', expand=True)
        satellites = ttk.Frame(tabs)
        tabs.add(satellites, text='卫星')
        labels = ('系统', '卫星号', '信号 ID', '仰角 (°)', '方位角 (°)', 'C/N₀ (dB-Hz)')
        self.table = ttk.Treeview(satellites, columns=labels, show='headings', selectmode='none')
        for label in labels:
            self.table.heading(label, text=label)
            self.table.column(label, width=92, minwidth=68, anchor='center')
        self.scroll_view(satellites, self.table)

        raw = ttk.Frame(tabs)
        tabs.add(raw, text='NMEA 报文')
        self.raw = tk.Text(raw, state='disabled', wrap='none', font='TkFixedFont', height=8)
        self.scroll_view(raw, self.raw)
        self.refresh()
        if port:
            self.device.set(port)
        self.controls()
        self.timer = root.after(150, self.poll)
        if port:
            root.after_idle(self.connect)

    @staticmethod
    def scroll_view(frame, widget):
        bar = ttk.Scrollbar(frame, orient='vertical', command=widget.yview)
        widget.configure(yscrollcommand=bar.set)
        bar.pack(side='right', fill='y')
        widget.pack(side='left', fill='both', expand=True)

    def refresh(self):
        devices = serial_devices()
        self.device.configure(values=devices)
        if not self.device.get():
            ch340 = [path for path in devices if 'usb-1a86_USB_Serial' in path]
            if len(ch340) == 1:
                self.device.set(ch340[0])
            elif len(devices) == 1:
                self.device.set(devices[0])

    def controls(self):
        connected = self.port is not None
        for widget in (self.device, self.connect_button, self.refresh_button):
            widget.state(['disabled' if connected else '!disabled'])
        self.disconnect_button.state(['!disabled' if connected else 'disabled'])

    def show_error(self, text):
        if text:
            self.error.configure(text=text)
            self.error.pack(fill='x', before=self.location, pady=(0, 4))
        else:
            self.error.pack_forget()

    def connect(self):
        if self.port is not None:
            return
        path = self.device.get().strip()
        if not path:
            self.show_error('请选择接收机的串口。')
            return
        self.device.set(path)
        self.show_error('')
        try:
            self.port = SerialPort(path)
        except (OSError, termios.error, ValueError) as exc:
            self.status.configure(text='连接失败')
            self.show_error(connection_error(path, exc))
            return
        self.controls()
        self.last_display = None
        self.render(self.receiver.snapshot())

    def disconnect(self):
        if self.port is not None:
            self.port.close()
            self.port = None
        self.receiver = NmeaMonitor()
        self.controls()
        self.render(self.receiver.snapshot())
        self.show_error('')

    @staticmethod
    def number(value, places, suffix=''):
        return '—' if value is None else f'{value:.{places}f}{suffix}'

    def render(self, sample):
        self.status.configure(text=self.health[sample['health']] if self.port else '未连接')
        if sample == self.last_display:
            return
        previous = self.last_display or {}
        self.last_display = sample
        self.count.configure(text=f"9600 · 8N1    {sample['valid_count']} 条报文 / {sample['bytes_received']} 字节")
        position = sample['position'] or {}
        mode = {2: '2D 定位', 3: '3D 定位'}.get(sample['mode'], '有效定位') if position else (
            '未定位' if sample['health'] == 'nmea' else '—')
        self.values['mode'].configure(text=mode)
        self.values['used'].configure(text=self.number(sample['used'], 0, ' 颗'))
        for axis in ('lat', 'lon'):
            self.values[axis].configure(text=self.number(position.get(axis), 7, '°'))
        for height in ('msl', 'ellipsoid'):
            self.values[height].configure(text=self.number(position.get(height), 2, ' m'))
        if previous.get('satellites') != sample['satellites']:
            self.table.delete(*self.table.get_children())
            for talker, signal, prn, elevation, azimuth, cn0 in sample['satellites']:
                row = self.constellations.get(talker, talker), prn, signal or None, elevation, azimuth, cn0
                self.table.insert('', 'end', values=tuple('—' if v is None else v for v in row))
        if previous.get('recent') != sample['recent']:
            tailing = self.raw.yview()[1] >= .99
            start = self.raw.yview()[0]
            self.raw.configure(state='normal')
            self.raw.delete('1.0', 'end')
            self.raw.insert('1.0', '\n'.join(sample['recent']))
            self.raw.configure(state='disabled')
            self.raw.yview_moveto(1 if tailing else start)

    def poll(self):
        if self.port:
            try:
                self.receiver.feed(self.port.read())
            except OSError as exc:
                self.disconnect()
                self.status.configure(text='串口已断开')
                self.show_error(connection_error(self.device.get(), exc))
            else:
                self.render(self.receiver.snapshot())
        self.timer = self.root.after(150, self.poll)

    def close(self):
        self.root.after_cancel(self.timer)
        if self.port:
            self.port.close()
        self.root.destroy()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('port', nargs='?', help='serial device to open, e.g. /dev/ttyUSB3')
    args = parser.parse_args()
    try:
        root = tk.Tk()
    except tk.TclError as exc:
        print(f'请在 Linux 桌面会话中运行：{exc}', file=sys.stderr)
        return 1
    Monitor(root, args.port)
    root.mainloop()
    return 0


if __name__ == '__main__':
    raise SystemExit(main())
