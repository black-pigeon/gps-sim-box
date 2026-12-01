#!/usr/bin/env python3
"""Display E316 GPS reports in a local Linux desktop window."""
import argparse
from datetime import datetime
import shutil
import tkinter as tk
from tkinter import ttk

from gps_desktop_link import Connection, ssh_command


CONSTELLATIONS = {0: 'GPS', 1: 'SBAS', 2: 'Galileo', 3: '北斗', 4: 'IMES', 5: 'QZSS', 6: 'GLONASS', 7: 'NavIC'}
MODES = {0: '定位状态未知', 1: '未定位', 2: '2D 定位', 3: '3D 定位'}
LINKS = {'stopped': '未连接', 'connecting': '连接中', 'retrying': '等待重连',
         'error': '连接失败', 'live': '实时接收'}


def number(value, digits, suffix=''):
    return '—' if value is None else f'{value:.{digits}f}{suffix}'


def current_position(status):
    data = status.get('tpv') or {}
    if status.get('link') == 'live' and not status['tpv_stale'] and data.get('mode', 0) >= 2:
        if 'lat' in data and 'lon' in data:
            return data
    return {}


class Monitor:
    def __init__(self, root, args):
        self.root = root
        self.connection = None
        self.position = {}
        self.rows = None
        self.error = ''
        root.title('E316 GPS 接收监视器')
        root.geometry('860x610')
        root.minsize(760, 500)
        root.protocol('WM_DELETE_WINDOW', self.close)

        content = ttk.Frame(root, padding=(18, 14))
        content.pack(fill='both', expand=True)
        content.columnconfigure(0, weight=1)
        content.rowconfigure(5, weight=1)
        toolbar = ttk.Frame(content)
        toolbar.grid(row=0, column=0, sticky='ew')
        self.host, self.user, self.device, self.password = (tk.StringVar(value=x) for x in
                                                          (args.host, args.user, args.device, ''))
        self.entries = []
        for i, (label, variable, width) in enumerate((('E316 地址', self.host, 16),
                                                      ('SSH 用户', self.user, 7),
                                                      ('串口', self.device, 13),
                                                      ('SSH 密码', self.password, 12))):
            ttk.Label(toolbar, text=label).grid(row=0, column=i, sticky='w', padx=(0, 10))
            entry = ttk.Entry(toolbar, textvariable=variable, width=width,
                              show='*' if variable is self.password else '')
            entry.grid(row=1, column=i, sticky='ew', padx=(0, 10), pady=(4, 0))
            entry.bind('<Return>', lambda _event: self.connect())
            self.entries.append(entry)
        toolbar.columnconfigure(3, weight=1)
        self.connect_button = ttk.Button(toolbar, text='连接', command=self.connect)
        self.connect_button.grid(row=1, column=4, padx=(0, 6))
        self.disconnect_button = ttk.Button(toolbar, text='断开', command=self.disconnect)
        self.disconnect_button.grid(row=1, column=5)

        link_line = ttk.Frame(content)
        link_line.grid(row=1, column=0, sticky='ew', pady=(14, 0))
        self.badge = ttk.Label(link_line, width=12, font=('TkDefaultFont', 11, 'bold'))
        self.badge.pack(side='left')
        self.received = ttk.Label(link_line)
        self.received.pack(side='left')
        self.detail = ttk.Label(content, foreground='#a14319', wraplength=700, padding=(0, 2))
        self.detail.grid(row=2, column=0, sticky='ew')
        self.detail.bind('<Configure>', lambda event: self.detail.configure(wraplength=event.width))

        location = ttk.LabelFrame(content, text='当前位置', padding=(12, 8))
        location.grid(row=3, column=0, sticky='ew', pady=(5, 13))
        for col in (1, 3):
            location.columnconfigure(col, weight=1, uniform='location')
        self.values = {}
        fields = (('mode', '定位状态'), ('gps_time', 'GPS 报告 UTC'), ('lat', '纬度'), ('lon', '经度'),
                  ('altHAE', '椭球高'), ('altMSL', '海拔（MSL）'), ('eph', '水平误差估计'), ('epv', '垂直误差估计'))
        for index, (key, title) in enumerate(fields):
            row, side = divmod(index, 2)
            ttk.Label(location, text=title).grid(row=row, column=2 * side, sticky='w', padx=(0, 12), pady=2)
            self.values[key] = ttk.Label(location, text='—', font=('TkDefaultFont', 10, 'bold'))
            self.values[key].grid(row=row, column=2 * side + 1, sticky='w', padx=(0, 10))
        self.copy = ttk.Button(location, text='复制经纬度', command=self.copy_position)
        self.copy.grid(row=4, column=0, columnspan=2, sticky='w', pady=(5, 0))
        self.copied = ttk.Label(location)
        self.copied.grid(row=4, column=2, columnspan=2, sticky='w')

        self.sky_info = ttk.Label(content, font=('TkDefaultFont', 10, 'bold'))
        self.sky_info.grid(row=4, column=0, sticky='w', pady=(0, 6))
        sky = ttk.Frame(content)
        sky.grid(row=5, column=0, sticky='nsew')
        sky.columnconfigure(0, weight=1)
        sky.rowconfigure(0, weight=1)
        columns = (('constellation', '星座', 120), ('sv', '卫星号', 90), ('signal', '信号号', 85),
                   ('cno', 'C/N₀ (dB-Hz)', 115), ('az', '方位角', 90), ('el', '仰角', 90), ('used', '参与解算', 95))
        self.tree = ttk.Treeview(sky, columns=[key for key, _, _ in columns], show='headings', selectmode='none')
        for key, title, width in columns:
            self.tree.heading(key, text=title)
            self.tree.column(key, width=width, minwidth=64, anchor='center')
        self.tree.tag_configure('used', foreground='#12633f')
        self.tree.grid(row=0, column=0, sticky='nsew')
        scrollbar = ttk.Scrollbar(sky, command=self.tree.yview)
        scrollbar.grid(row=0, column=1, sticky='ns')
        self.tree.configure(yscrollcommand=scrollbar.set)

        self.tick()
        if args.auto_connect:
            root.after(100, self.connect)

    def connect(self):
        if self.connection and self.connection.snapshot()['link'] != 'error':
            return
        self.error = ''
        host, user, device = (v.get().strip() for v in (self.host, self.user, self.device))
        password = self.password.get()
        try:
            argv = ssh_command(host, user, device, bool(password))
            if password and not shutil.which('sshpass'):
                raise ValueError('密码连接需要主机安装 sshpass，也可以使用 SSH 密钥')
        except ValueError as exc:
            self.error = str(exc)
            return
        self.connection = Connection(device, lambda: argv, password)
        self.connection.start()

    def disconnect(self):
        if self.connection:
            self.connection.close(wait=False)
            self.connection = None
        self.error = ''
        self.password.set('')

    def close(self):
        if self.connection:
            self.connection.close()
        self.root.destroy()

    def copy_position(self):
        pos = current_position(self.connection.snapshot()) if self.connection else {}
        if pos:
            self.root.clipboard_clear()
            self.root.clipboard_append(f"{pos['lat']:.8f}, {pos['lon']:.8f}")
            self.copied.configure(text='已复制')

    def tick(self):
        status = self.connection.snapshot() if self.connection else {'link': 'stopped', 'detail': self.error}
        self.render(status)
        self.root.after(250, self.tick)

    def render(self, status):
        link = status['link']
        active = link in ('live', 'connecting', 'retrying')
        for widget in [self.connect_button, *self.entries]:
            widget.configure(state='disabled' if active else 'normal')
        self.disconnect_button.configure(state='normal' if active or self.password.get() else 'disabled')
        receiving = link == 'live' and status.get('stream') == 'live'
        badge = '报文超时' if link == 'live' and not receiving else LINKS[link]
        color = '#12633f' if receiving else '#a14319' if link != 'stopped' else '#50555a'
        self.badge.configure(text=badge, foreground=color)
        detail = self.error or status['detail']
        if 'Permission denied' in detail:
            detail = 'SSH 认证失败，请检查用户名和密码，或使用已授权的 SSH 密钥。'
        elif 'Host key verification failed' in detail or 'HOST IDENTIFICATION HAS CHANGED' in detail:
            detail = 'SSH 主机身份无法验证。请先在终端核对 E316 的指纹。'
        self.detail.configure(text=detail)
        stamp = status.get('received_at')
        local_time = datetime.fromisoformat(stamp).astimezone().strftime('%H:%M:%S') if stamp else '—'
        age = number(status.get('age_s'), 1, ' 秒')
        self.received.configure(text=f'主机收包  {local_time}     距上次收包  {age}')

        tpv = status.get('tpv') if link == 'live' and not status['tpv_stale'] else None
        position = current_position(status)
        if tpv is not None:
            mode = MODES[tpv['mode']]
        else:
            mode = '定位报文过期' if status.get('tpv') else '等待 TPV'
        if tpv and tpv['mode'] >= 2 and not position:
            mode += '（无经纬度）'
        values = dict(mode=mode, gps_time=(tpv or {}).get('time', '—'))
        for field in ('lat', 'lon', 'altHAE', 'altMSL', 'eph', 'epv'):
            angle = field in ('lat', 'lon')
            values[field] = number(position.get(field), 8 if angle else 2, '°' if angle else ' m')
        for field, text in values.items():
            self.values[field].configure(text=text)
        self.copy.configure(state='normal' if position else 'disabled')
        if position != self.position:
            self.copied.configure(text='')
        self.position = position

        sky = status.get('sky') if link == 'live' and not status['sky_stale'] else None
        if sky is None:
            heading = '卫星  ·  报文过期' if status.get('sky') else '卫星  ·  等待 SKY'
            satellites = []
        else:
            heading = (f"卫星  ·  报告 {sky.get('nSat', '—')} 颗    参与解算 {sky.get('uSat', '—')} 颗"
                       f"    HDOP {number(sky.get('hdop'), 2)}    PDOP {number(sky.get('pdop'), 2)}")
            if sky['satellite_detail'] == 'unreported':
                heading += '    本历元无逐星明细'
            satellites = sorted(sky['satellites'], key=lambda s: (not s['used'], -s.get('ss', -1), s.get('svid', 0)))
        self.sky_info.configure(text=heading)
        if satellites != self.rows:
            top = self.tree.yview()[0]
            self.tree.delete(*self.tree.get_children())
            for sat in satellites:
                constellation = sat.get('gnssid')
                values = (CONSTELLATIONS.get(constellation, constellation if constellation is not None else '—'),
                          sat.get('svid', sat.get('PRN', '—')), sat.get('sigid', '—'), number(sat.get('ss'), 1),
                          number(sat.get('az'), 0, '°'), number(sat.get('el'), 0, '°'), '是' if sat['used'] else '否')
                self.tree.insert('', 'end', values=values, tags=('used',) if sat['used'] else ())
            self.tree.yview_moveto(top)
            self.rows = satellites


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--host', default='192.168.2.1')
    parser.add_argument('--user', default='root')
    parser.add_argument('--device', default='/dev/ttyPS1')
    parser.add_argument('--no-connect', dest='auto_connect', action='store_false')
    args = parser.parse_args()
    try:
        root = tk.Tk()
    except tk.TclError as exc:
        parser.exit(1, f'无法打开桌面窗口: {exc}\n')
    Monitor(root, args)
    root.mainloop()


if __name__ == '__main__':
    main()
