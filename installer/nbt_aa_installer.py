#!/usr/bin/env python3
"""NBT Android Auto installer.

Writes the Android Auto package (service + the iDrive "CarPlay / CarLife" entry, under Multimedia or ConnectedDrive
depending on the payload) to a BMW NBT head unit over
SSH. The user only enters the head unit's IP address and the root password (and, if the search does not find it, the
address of the car's gateway); nothing is stored on the computer.

What it changes on the head unit (and nothing else):
  /var/opt/hmi/data/rw/NbtAndroidAutoRT/        service binaries, certificates, boot.sh, restart.sh, vid.dpi, logs/,
                                                snapshots/ (written by the "restart" button)
  /var/opt/hmi/data/rw/Plugins/NbtAndroidAuto/  HMI plugin (menu entry)
Every file is written as <name>.tmp, read back and compared byte by byte, and only then renamed into place, so a
running HMI never sees a half-written file. Uninstall removes exactly these two directories. In memory only (gone at the
next reboot): boot.sh's link of the CarPlay call library for natp (/opt/speech/lib/liba2i_client.so), /fs/ram3, /dev/shmem.

GUI:  python3 nbt_aa_installer.py
CLI:  python3 nbt_aa_installer.py --cli install|uninstall|logs|reboot [--host 169.254.199.99] [--gateway 169.254.x.x]
Language: the window follows the computer's language; --lang de|en|zh (or NBT_INSTALLER_LANG) overrides it.
Needs: Python 3.8+ with tkinter (GUI) and paramiko (pip install paramiko). The release builds bundle both.
"""
import argparse
import getpass
import hashlib
import io
import ipaddress
import json
import locale
import os
import queue
import re
import socket
import struct
import sys
import threading
import time
import zipfile
from pathlib import Path

try:
    import paramiko
except ImportError:  # shown nicely by the GUI / CLI below
    paramiko = None

APP_NAME = 'NBT CarPlay / CarLife Installer'
AUTHOR = '蓝衫'
DEFAULT_HOST = '169.254.199.99'
DEFAULT_PASSWORD = 'ts&SK412'   # the NBT's default root password (docs/SSH-ACCESS-SERIAL.md): pre-filled, still editable in the window
RT_DIR = '/var/opt/hmi/data/rw/NbtAndroidAutoRT'
PLUGIN_DIR = '/var/opt/hmi/data/rw/Plugins/NbtAndroidAuto'

# ---- ported from the 2026.12.08 汉化版 installer (see docs below) ----------------
# 扩展插件（extension plugins）: every <id>/plugin.json under these folders is installed on top of the main package.
# The packaged one ships in payload/plugins, the external one sits next to the exe so a plugin can be added without
# repacking the installer.
PLUGINS_SUBDIR = 'plugins'
PLUGINS_ROOT = '/var/opt/hmi/data/rw/Plugins'
PLUGINS_REGISTRY = '/plugins.installed'      # under RT_DIR: the list uninstall removes again
# CarLife instead of Android Auto: in accessory mode an Android phone has the same USB identity (18d1:2d00/2d01) for
# both, so nothing on the bus tells them apart and the choice is this file in the package (boot.sh reads it).
CARLIFE_SWITCH = '/carlife.off'
# Knob direction: NBT_KNOB_INVERT=1 makes nbt_knob turn the iDrive rotary the other way round (boot.sh reads this file).
KNOB_SWITCH = '/knob-invert'
# 1.6.1 and older offered a "low load" bundle. The option is gone; every install now removes the flags that bundle
# wrote, so a car that had it on comes back to 60 fps, full resolution and cluster guidance. The flags themselves stay
# supported by boot.sh / nbt_decoder for manual debugging; the four flags the bundle also removed are not touched.
LEGACY_LOWLOAD_FLAGS = ('decoder.30fps', 'decoder.800', 'cluster-off', 'gpu-watch.off', 'hold-back-off',
                        'decoder.novolume')
LEGACY_LOWLOAD_STALE = 'decoder.stale'
# An entry menu is chosen when installing: 'connected' = ConnectedDrive (OnlineServices), 'media' = Multimedia.
MENU_DEFAULT = 'connected'
WEIGHT_DEFAULT = 200        # the weight this installer's payloads have always used; the 汉化版 default is 9999


def payload_dir():
    """The package folder: the bundled one, or --payload (a hidden switch used to install an external payload)."""
    override = globals().get('PAYLOAD_OVERRIDE')
    if override:
        return Path(override)
    base = Path(getattr(sys, '_MEIPASS', Path(__file__).resolve().parent))
    return base / 'payload'


# Set by --payload: a payload folder that is not the bundled one (a locally rebuilt package, for instance).
PAYLOAD_OVERRIDE = None

CREDITS = (
    "NBT Android Auto 安装器\n"
    "\n"
    "Android Auto 核心与控制器代码：NBT-AAD，版权所有 (c) 2026 nanaisu，\n"
    "  https://github.com/Sq00ky/Supra-iDrive6-Android-Auto\n"
    "画面、CarPlay、车内音频、通话、仪表列表、iDrive 页面与车机重启：Valentin Radu，\n"
    "  https://github.com/valinet/nbt-android-auto\n"
    "上游项目：https://github.com/JayJay3071/nbt-android-auto\n"
    "Baidu CarLife 支持与中文化：蓝衫\n"
    "感谢㫨恏提供的思路和支持\n"
    "\n"
    "CarLife 支持与中文界面由本分支添加；车机程序、插件与二进制文件为原作者的作品。\n"
)


def ui_asset(name):
    """A file of the window's own (the car picture): bundled next to the payload, not part of it."""
    base = Path(getattr(sys, '_MEIPASS', Path(__file__).resolve().parent))
    return base / 'ui_assets' / name


# --------------------------------------------------------------------------------------------------------------------
# texts: German, English, Chinese. The window follows the computer's language; --lang de|en|zh (or the environment
# variable NBT_INSTALLER_LANG) overrides it.
def _language_from_argv():
    argv = sys.argv[1:]
    for i, arg in enumerate(argv):
        if arg == '--lang' and i + 1 < len(argv):
            return argv[i + 1]
        if arg.startswith('--lang='):
            return arg.split('=', 1)[1]
    return ''


def _ui_language():
    for candidate in (_language_from_argv(), os.environ.get('NBT_INSTALLER_LANG', '')):
        if candidate.strip().lower() in ('de', 'en', 'zh'):
            return candidate.strip().lower()
    names = [os.environ.get(k, '') for k in ('LC_ALL', 'LC_MESSAGES', 'LANG')]
    try:
        names.append(locale.getlocale()[0] or '')
    except ValueError:
        pass
    if sys.platform == 'win32':
        try:
            import ctypes
            primary = ctypes.windll.kernel32.GetUserDefaultUILanguage() & 0x3ff   # 0x04 Chinese, 0x07 German
            if primary == 0x04:
                return 'zh'
            if primary == 0x07:
                return 'de'
        except Exception:
            pass
    for name in names:
        lowered = (name or '').lower()
        if lowered.startswith(('zh', 'chinese')):
            return 'zh'
        if lowered.startswith(('de', 'german')):
            return 'de'
    return 'en'


LANG = _ui_language()
_LANG_INDEX = {'de': 0, 'en': 1, 'zh': 2}[LANG]
T = {
    # the window
    'host': ('IP-Adresse des NBT', 'NBT IP address', 'NBT 的 IP 地址'),
    'port': ('Port', 'Port', '端口'),
    'user': ('Benutzer', 'User', '用户名'),
    'password': ('Passwort', 'Password', '密码'),
    'install': ('Installieren / Aktualisieren', 'Install / Update', '安装 / 更新'),
    'uninstall': ('Deinstallieren', 'Uninstall', '卸载'),
    'logs': ('Fahrzeug-Logs auf den Desktop exportieren', 'Export vehicle logs to Desktop',
             '导出车机日志到桌面'),
    'intro': ('Laptop per Ethernet (ENET) mit dem Auto verbinden, Zuendung an, IP und root-Passwort eingeben.',
              'Connect the laptop to the car via Ethernet (ENET), ignition on, enter IP and root password.',
              '用网线（ENET）把电脑和车连起来，打开点火，输入 IP 和 root 密码。'),
    'confirm_uninstall': ('CarPlay / CarLife wirklich vom NBT entfernen?',
                          'Really remove CarPlay / CarLife from the NBT?',
                          '确定要从 NBT 上卸载 CarPlay / CarLife 吗？'),
    'gateway': ('Gateway', 'Gateway', '网关'),
    'gateway_hint': ('fuer "System neu starten"', 'for "Restart system"', '用于“重启系统”'),
    'gateway_search': ('Suchen', 'Search', '搜索'),
    'busy': ('Bitte warten ...', 'Please wait ...', '请稍候 …'),
    'error': ('Fehler', 'Error', '错误'),
    'port_invalid': ('Port?', 'Port?', '端口？'),
    'no_paramiko': ('Das Python-Paket "paramiko" fehlt: pip install paramiko',
                    'The Python package "paramiko" is missing: pip install paramiko',
                    '缺少 Python 包 "paramiko"：pip install paramiko'),
    'package_line': ('Paket: %s (%d Dateien)', 'Package: %s (%d files)', '安装包：%s（%d 个文件）'),
    'payload_error': ('%s: Nutzlast: %s', '%s: payload: %s', '%s：安装包：%s'),
    'author': ('Autor: %s', 'Author: %s', '作者：%s'),
    'form_title': ('Verbindung zum NBT', 'Connection to the NBT', '连接车机'),
    'log_title': ('Protokoll', 'Log', '日志'),
    'files': ('Dateien', 'files', '个文件'),
    # the connection
    'login_failed': ('Anmeldung fehlgeschlagen: Benutzer oder Passwort falsch.',
                     'Login failed: wrong user or password.', '登录失败：用户名或密码错误。'),
    'ssh_rsa': ('Das NBT bietet nur ssh-rsa-Hostschluessel an, die paramiko %s nicht mehr unterstuetzt. paramiko 3.x '
                'verwenden: pip install "paramiko>=3.4,<4"',
                'The NBT only offers ssh-rsa host keys, which paramiko %s no longer supports. Use paramiko 3.x: '
                'pip install "paramiko>=3.4,<4"',
                'NBT 只提供 ssh-rsa 主机密钥，paramiko %s 已不再支持。请改用 paramiko 3.x：'
                'pip install "paramiko>=3.4,<4"'),
    'ssh_error': ('SSH-Fehler: %s', 'SSH error: %s', 'SSH 错误：%s'),
    'no_connection': ('Keine Verbindung zu %s:%d (%s). Kabel, IP-Adresse und Zuendung pruefen.',
                      'No connection to %s:%d (%s). Cable, IP address and ignition?',
                      '无法连接 %s:%d（%s）。请检查网线、IP 地址和点火状态。'),
    'timeout': ('Zeitueberschreitung: %s', 'Timeout: %s', '超时：%s'),
    'command_failed': ('Befehl fehlgeschlagen (%d): %s\n%s', 'Command failed (%d): %s\n%s', '命令失败（%d）：%s\n%s'),
    'readback_mismatch': ('Ruecklesen stimmt nicht ueberein: %s', 'Read-back mismatch: %s', '回读不一致：%s'),
    # the payload and the checks on the head unit
    'payload_missing': ('Nutzlast fehlt: %s', 'Payload missing: %s', '安装包缺失：%s'),
    'payload_damaged': ('Nutzlast beschaedigt: %s', 'Payload damaged: %s', '安装包已损坏：%s'),
    'system': ('System: %s', 'System: %s', '系统：%s'),
    'not_qnx': ('Das ist kein QNX-Head-Unit (uname: %s).', 'This is not a QNX head unit (uname: %s).',
                '这不是 QNX 主机（uname：%s）。'),
    'check_ok': ('  ok      ', '  ok      ', '  正常    '),
    'check_missing': ('  FEHLT   ', '  MISSING ', '  缺失    '),
    'check_warning': ('  Warnung ', '  warning ', '  警告    '),
    'check_hmi': ('HMI-Datenverzeichnis /var/opt/hmi/data/rw', 'HMI data directory /var/opt/hmi/data/rw',
                  'HMI 数据目录 /var/opt/hmi/data/rw'),
    'check_nme': ('Cinemo NmeCmdLine (Video-Decoder)', 'Cinemo NmeCmdLine (video decoder)',
                  'Cinemo NmeCmdLine（视频解码器）'),
    'check_cinemo': ('Cinemo-Konfiguration', 'Cinemo configuration', 'Cinemo 配置'),
    'check_dsi': ('DSI-Bibliothek (iDrive-Controller)', 'DSI library (iDrive controller)', 'DSI 库（iDrive 旋钮）'),
    'check_display': ('DisplayManager', 'DisplayManager', 'DisplayManager'),
    'unsupported_hu': ('Nicht unterstuetztes Head-Unit: %s nicht gefunden. Nur das originale NBT wird unterstuetzt.',
                       'Unsupported head unit: %s not found. Only the original NBT is supported.',
                       '不支持的主机：未找到 %s。仅支持原厂 NBT。'),
    'other_solution': ('  Warnung eine andere Android-Auto-Loesung (NbtAad) ist installiert - nicht beide zugleich '
                       'betreiben',
                       '  warning another Android Auto solution (NbtAad) is installed - do not run both at once',
                       '  警告 已安装另一套 Android Auto 方案（NbtAad）——不要同时运行'),
    'hmi_readonly': ('Das HMI-Datenverzeichnis ist schreibgeschuetzt.', 'The HMI data directory is read-only.',
                     'HMI 数据目录是只读的。'),
    # install
    'package': ('Paket %s, %d Dateien', 'Package %s, %d files', '安装包 %s，共 %d 个文件'),
    'same_file': ('  gleich %-46s %8d Bytes', '  same  %-46s %8d bytes', '  不变  %-46s %8d 字节'),
    'write_file': ('  neu   %-46s %8d Bytes', '  write %-46s %8d bytes', '  写入  %-46s %8d 字节'),
    'unchanged': ('  %d von %d Dateien unveraendert, nicht neu geschrieben',
                  '  %d of %d files unchanged, not written again', '  %d / %d 个文件未变化，未重新写入'),
    'done_install': ('Fertig. Jetzt das iDrive neu starten (Ein/Aus-Knopf ca. 30 s halten). Danach: %s -> '
                     'CarPlay / CarLife.',
                     'Done. Now restart iDrive (hold the power button for about 30 s). Then: %s -> '
                     'CarPlay / CarLife.',
                     '完成。现在请重启 iDrive（长按电源键约 30 秒）。之后：%s → CarPlay / CarLife。'),
    # the menu the payload installs its entry into: read from plugin/NbtAndroidAuto.xml, never assumed
    'menu_multimedia': ('Multimedia', 'Multimedia', '多媒体'),
    'menu_connecteddrive': ('ConnectedDrive', 'ConnectedDrive', '互联驾驶'),
    'gateway_found': ('Gateway des Autos gefunden und gespeichert (fuer "System neu starten"): %s',
                      'Found and stored the gateway of the car (for "Restart system"): %s',
                      '已找到并保存车的网关（用于“重启系统”）：%s'),
    'gateway_missing': ('Gateway des Autos nicht gefunden: "System neu starten" auf der Seite geht erst, wenn seine '
                        'IP-Adresse eingetragen ist. Dazu die Adresse oben ins Feld "Gateway" schreiben (zeigen z. B. '
                        'ISTA oder E-Sys an) und noch einmal installieren.',
                        'The gateway of the car was not found: "Restart system" on the page only works once its IP '
                        'address is set. Enter it in the "Gateway" field above (shown e.g. by ISTA or E-Sys) and '
                        'install again.',
                        '未找到车的网关：页面上的“重启系统”要等网关 IP 填好才可用。请在上面的“网关”栏填入地址'
                        '（ISTA 或 E-Sys 会显示），然后重新安装。'),
    'gateway_searching': ('Suche das Gateway des Autos ...', 'Searching for the gateway of the car ...',
                          '正在搜索车的网关 …'),
    'gateway_search_found': ('Gateway gefunden: %s', 'Gateway found: %s', '已找到网关：%s'),
    'gateway_search_none': ('Kein Gateway gefunden. Ist das Kabel am Auto und die Zuendung an? Die Adresse kann auch '
                            'von Hand eingetragen werden.',
                            'No gateway found. Is the cable in the car and the ignition on? The address can also be '
                            'entered by hand.',
                            '未找到网关。网线插好了吗？点火打开了吗？也可以手动填写地址。'),
    'gateway_bad': ('Die Gateway-Adresse ist keine IPv4-Adresse: %s', 'The gateway address is not an IPv4 address: %s',
                    '网关地址不是 IPv4 地址：%s'),
    'gateway_stored': ('Gateway gespeichert (fuer "System neu starten"): %s', 'Stored the gateway (for "Restart system"): %s',
                       '已保存网关（用于“重启系统”）：%s'),
    # uninstall
    'hmi_dir_missing': ('HMI-Datenverzeichnis nicht gefunden.', 'HMI data directory not found.', '未找到 HMI 数据目录。'),
    'stopping_service': ('  CarPlay-/CarLife-Dienst wird gestoppt', '  stopping the CarPlay / CarLife service',
                         '  正在停止 CarPlay / CarLife 服务'),
    'removed': ('entfernt', 'removed', '已删除'),
    'not_removed': ('NICHT entfernt', 'NOT removed', '未删除'),
    'could_not_remove': ('Konnte nicht entfernt werden: %s', 'Could not remove %s', '无法删除：%s'),
    'done_uninstall': ('Entfernt. Nach dem naechsten iDrive-Neustart ist der Menuepunkt weg.',
                       'Removed. The menu entry is gone after the next iDrive restart.',
                       '已卸载。下次重启 iDrive 后菜单项就会消失。'),
    # logs and reboot
    'logs_saved': ('%d Dateien gespeichert: %s', '%d files saved: %s', '已保存 %d 个文件：%s'),
    'rebooting': ('Starte die Head Unit neu (nbt_reset ueber das Gateway) ...',
                  'Rebooting the head unit (nbt_reset through the gateway) ...',
                  '正在重启主机（通过网关执行 nbt_reset）…'),
    'rebooted': ('Die Head Unit startet neu.', 'The head unit is rebooting.', '主机正在重启。'),
    'nbt_reset_failed': ('nbt_reset fehlgeschlagen (%d): %s', 'nbt_reset failed (%d): %s', 'nbt_reset 失败（%d）：%s'),
    # the command line
    'cli_description': ('Installiert CarPlay / CarLife auf einem originalen BMW NBT (QNX).',
                        'Installs CarPlay / CarLife on an original BMW NBT (QNX).',
                        '在原厂宝马 NBT（QNX）上安装 CarPlay / CarLife。'),
    'cli_help': ('ohne Fenster ausfuehren', 'run without a window', '不打开窗口，直接运行'),
    'cli_host': ('IP-Adresse des NBT', 'NBT IP address', 'NBT 的 IP 地址'),
    'cli_output': ('Logs: Zieldatei (zip)', 'logs: target zip file', '日志：目标 zip 文件'),
    'cli_force': ('Installieren: jede Datei schreiben, auch die unveraenderten',
                  'install: write every file, also the unchanged ones', '安装：写入所有文件，包括未变化的'),
    'cli_gateway': ('Installieren: IP-Adresse des Gateway des Autos fuer "System neu starten" (Standard: wird gesucht)',
                    'install: IP address of the car\'s gateway for "Restart system" (default: searched)',
                    '安装：车的网关 IP（用于“重启系统”，默认自动搜索）'),
    'cli_lang': ('Sprache der Oberflaeche: de, en oder zh (Standard: die des Computers)',
                 'interface language: de, en or zh (default: the computer\'s)', '界面语言：de、en 或 zh（默认跟随系统）'),

    # ---- ported from the 2026.12.08 汉化版: CarLife / knob / entry menu / plugins / restart / credits ----
    'restart': ('NBT neu starten', 'Restart NBT', '重启 NBT'),
    'credits': ('Danksagung / Lizenz', 'Credits / License', '鸣谢 / 许可'),
    'confirm_restart': ('NBT jetzt neu starten? Der Bildschirm wird kurz schwarz, Radio und Navigation sind etwa '
                        'eine Minute lang weg.',
                        'Restart the NBT now? The screen goes black for a moment, radio and navigation are gone for '
                        'about a minute.',
                        '现在重启 NBT 吗？屏幕会短时间黑屏，收音机和导航会中断大约一分钟。'),
    'ask_restart': ('Installiert. Der Menuepunkt erscheint erst nach einem Neustart des NBT. Jetzt neu starten?',
                    'Installed. The menu entry only appears after a restart of the NBT. Restart now?',
                    '已安装完成。菜单项要等 NBT 重启后才会出现。现在重启吗？'),
    'ask_restart_removed': ('Entfernt. Der Menuepunkt verschwindet erst nach einem Neustart des NBT. Jetzt neu '
                            'starten?',
                            'Removed. The menu entry only disappears after a restart of the NBT. Restart now?',
                            '已移除。菜单项要等 NBT 重启后才会消失。现在重启吗？'),
    'restart_sending': ('Schicke den Neustart direkt an das Gateway %s ...',
                        'Sending the restart straight to the gateway %s ...',
                        '正在把重启指令直接发给网关 %s ……'),
    'restart_no_gateway': ('Kein Gateway gefunden: bitte die IP in das Feld "Gateway" eintragen und noch einmal '
                           'installieren.',
                           'No gateway found: put its IP into the "Gateway" field and install once more.',
                           '没有找到网关：请把地址填进上面的“网关”一栏，然后再安装一次。'),
    'restart_unreachable': ('Das Gateway %s ist nicht erreichbar (%s). Stimmt die Adresse, ist die Zuendung an?',
                            'The gateway %s cannot be reached (%s). Is the address right, is the ignition on?',
                            '网关 %s 无法连接（%s）。地址对吗？点火开关打开了吗？'),
    'restart_refused': ('Das NBT hat den Neustart abgelehnt (Antwort 7F 11 %02X).',
                        'The NBT refused the restart (answer 7F 11 %02X).',
                        'NBT 拒绝了重启请求（应答 7F 11 %02X）。'),
    'restart_no_answer': ('Das Gateway %s hat den Neustart nicht bestaetigt.',
                          'The gateway %s did not confirm the restart.',
                          '网关 %s 没有确认重启。'),
    'done_restart': ('Das NBT startet neu.', 'The NBT is restarting.', 'NBT 正在重启。'),
    'version_unknown': ('unbekannt (nicht mehr im Systemlog; nach einem Neustart wieder da)',
                        'unknown (no longer in the system log; back after a restart)',
                        '未知（系统日志里已经没有了；NBT 重启后会重新出现）'),
    'carlife_on': ('CarLife aktiv (Android Auto aus)', 'CarLife on (Android Auto on the same port is off)',
                   'CarLife 已启用（只在 CarLife 模式运行）'),
    'menu_label': ('Menueplatz des Eintrags', 'Entry menu', '入口菜单位置'),
    'menu_connected': ('ConnectedDrive (empfohlen)', 'ConnectedDrive (recommended)', '互联驾驶（推荐）'),
    'menu_media': ('Multimedia (Ersatz)', 'Multimedia (fallback)', '多媒体（备用）'),
    'menu_on': ('Eintrag steht in: %s', 'Entry is in: %s', '入口已写进：%s'),
    'lowload_removed': ('Sparmodus-Flags entfernt (1.6.1 und aelter)',
                        'Removed the low-load flags (1.6.1 and older)',
                        '已清除旧版低负载标志'),
    'knob_mode': ('Drehregler umkehren (CarLife: Regler dreht verkehrt)',
                  'Invert the knob (CarLife: the rotary turns the wrong way)',
                  '旋钮方向反转（CarLife 里旋钮反着走时勾上）'),
    'knob_on': ('Drehregler umgekehrt: NBT_KNOB_INVERT=1 beim Start (nach einem Neustart aktiv)',
                'Knob inverted: NBT_KNOB_INVERT=1 at boot (active after a restart)',
                '旋钮方向已反转：车机开机时 NBT_KNOB_INVERT=1（重启后生效）'),
    'knob_off': ('Drehregler wie ab Werk (kein NBT_KNOB_INVERT)',
                 'Knob as from the factory (no NBT_KNOB_INVERT)',
                 '旋钮方向按原厂（不设 NBT_KNOB_INVERT）'),
    'plugin_section': ('Zusatz-Plugins', 'Extension plugins', '扩展插件'),
    'plugin_none': ('Keine Zusatz-Plugins', 'No extension plugins', '没有扩展插件'),
    'plugin_read': ('Plugin-Beschreibung nicht lesbar: %s (%s)',
                    'Plugin description unreadable: %s (%s)',
                    '插件说明文件读不出来：%s（%s）'),
    'plugin_empty': ('Plugin %s hat keine Dateien', 'Plugin %s has no files', '插件 %s 里没有文件'),
    'plugin_outside': ('Plugin %s will nach %s schreiben (ausserhalb von %s)',
                       'Plugin %s wants to write to %s (outside %s)',
                       '插件 %s 想写到 %s 以外的位置：%s'),
    'plugin_damaged': ('Plugin-Datei beschaedigt: %s', 'Plugin file damaged: %s',
                       '插件文件校验失败（内容已损坏）：%s'),
    'guard_was': ('Hinweis: der Neustart-Schutz hatte den Autostart abgeschaltet (%s). Der Schutz ist jetzt '
                  'zurueckgesetzt.',
                  'Note: the restart guard had switched the autostart off (%s). The guard is reset now.',
                  '注意：重启保护曾经关掉了自动启动（%s）。现在保护已复位。'),
    'nbt_version': ('NBT-Version: ', 'NBT version: ', 'NBT 版本：'),
    'hmi_version': ('HMI-Version: ', 'HMI version: ', 'HMI 版本：'),
    'nbt_clock': ('NBT-Uhr: ', 'NBT clock: ', 'NBT 时钟：'),
    'clock_warning': ('Warnung: die Uhr des NBT steht auf %s. Ein falsches Datum laesst Android Auto die Verbindung '
                      'zum Handy trennen. Bitte Datum und Uhrzeit im iDrive einstellen.',
                      'Warning: the NBT\'s clock is %s. A wrong date makes Android Auto drop the phone connection. '
                      'Please set date and time in iDrive.',
                      '警告：NBT 的时钟是 %s。日期不对会让 Android Auto 断开与手机的连接。请在 iDrive 里设置日期和时间。'),
    'old_package': ('Auf dem NBT liegt ein Paket von 2026.11.28 oder aelter (%s). Dieses Paket hat andere Dateien und '
                    'einen anderen Menueplatz: bitte zuerst "Deinstallieren", das NBT neu starten und dann noch '
                    'einmal "Installieren / Aktualisieren". Es wurde nichts geschrieben.',
                    'The head unit has a package of 2026.11.28 or older (%s). This package has other files and another '
                    'menu place: please click "Uninstall" first, restart the NBT and then click "Install / Update" '
                    'again. Nothing was written.',
                    'NBT 上是 2026.11.28 或更早的旧安装包（%s）。旧包的文件和菜单位置都不一样：请先点“卸载”，重启 NBT，'
                    '然后再点“安装 / 更新”。本次没有写入任何文件。'),
    'cli_payload': ('Verzeichnis des Pakets (Standard: das mitgelieferte payload)',
                    'payload directory (default: the bundled payload)',
                    '安装包目录（默认：内置 payload）'),
    'cli_menu': ('Menueplatz des Eintrags: connected = ConnectedDrive, media = Multimedia',
                 'menu place of the entry: connected = ConnectedDrive, media = Multimedia',
                 '入口菜单位置：connected = 互联驾驶（默认），media = 多媒体'),
    'cli_weight': ('Reihenfolge im Menue: groessere Zahl weiter unten (9999 = zuletzt)',
                   'order inside the menu: a larger number sorts further down (9999 = last)',
                   '菜单里的排序：数字越大越靠后（9999 = 排最后）'),
    'cli_knob': ('Drehregler: normal = wie die Serie, invert = umgekehrt (CarLife dreht verkehrt)',
                 'knob: normal = as from the factory, invert = the other way round (CarLife rotary reversed)',
                 '旋钮方向：normal = 原厂，invert = 反转（CarLife 里旋钮反着走时用）'),
    'cli_plugins': ('Zusatz-Plugins auflisten und beenden', 'list the extension plugins and exit',
                    '列出扩展插件后退出'),
}


def tr(key):
    return T[key][_LANG_INDEX]


class InstallError(Exception):
    pass


# --------------------------------------------------------------------------------------------------------------------
# SSH access (exec channels only: the NBT's sshd has no reliable SFTP)
class Nbt:
    def __init__(self, host, port, user, password=None, key_file=None, log=print):
        self.log = log
        self.client = paramiko.SSHClient()
        # Lay users cannot verify host keys; the link is a direct cable to the car. The fingerprint is logged.
        self.client.set_missing_host_key_policy(paramiko.AutoAddPolicy())
        try:
            pkey = paramiko.RSAKey.from_private_key_file(key_file) if key_file else None
            self.client.connect(host, port=port, username=user, password=password, pkey=pkey,
                                disabled_algorithms={'pubkeys': ['rsa-sha2-512', 'rsa-sha2-256']} if pkey else None,
                                look_for_keys=False, allow_agent=False, timeout=20, banner_timeout=60,
                                auth_timeout=60)
        except paramiko.AuthenticationException:
            raise InstallError(tr('login_failed'))
        except paramiko.SSHException as exc:
            if 'host key' in str(exc).lower():
                raise InstallError(tr('ssh_rsa') % paramiko.__version__)
            raise InstallError(tr('ssh_error') % exc)
        except (socket.timeout, OSError) as exc:
            raise InstallError(tr('no_connection') % (host, port, exc))
        key = self.client.get_transport().get_remote_server_key()
        self.log('SSH %s@%s:%d  host key %s %s' % (user, host, port, key.get_name(),
                                                   hashlib.sha256(key.asbytes()).hexdigest()[:32]))
        self.client.get_transport().set_keepalive(15)

    def close(self):
        self.client.close()

    def run(self, command, stdin=b'', timeout=120, check=True):
        channel = self.client.get_transport().open_session(timeout=20)
        channel.settimeout(timeout)
        channel.exec_command(command)
        if stdin:
            view = memoryview(stdin)
            for offset in range(0, len(view), 32768):
                channel.sendall(view[offset:offset + 32768])
        channel.shutdown_write()
        out, err = bytearray(), bytearray()
        deadline = time.monotonic() + timeout
        while True:
            while channel.recv_ready():
                out.extend(channel.recv(65536))
            while channel.recv_stderr_ready():
                err.extend(channel.recv_stderr(65536))
            if channel.exit_status_ready() and not channel.recv_ready() and not channel.recv_stderr_ready():
                break
            if time.monotonic() > deadline:
                channel.close()
                raise InstallError(tr('timeout') + command)
            time.sleep(0.02)
        code = channel.recv_exit_status()
        channel.close()
        if check and code != 0:
            raise InstallError(tr('command_failed') % (code, command, (err or out).decode('utf-8', 'replace')))
        return code, bytes(out), bytes(err)

    def put(self, data, target, mode):
        """Write data to target atomically: target.tmp, read back, compare, chmod, rename."""
        tmp = target + '.tmp'
        self.run("cat > '%s'" % tmp, stdin=data)
        _, back, _ = self.run("cat '%s'" % tmp)
        if back != data:
            self.run("rm -f '%s'" % tmp, check=False)
            raise InstallError(tr('readback_mismatch') + target)
        self.run("chmod %s '%s' && mv '%s' '%s'" % (mode, tmp, tmp, target))


# --------------------------------------------------------------------------------------------------------------------
def _crc_table():
    table = []
    for i in range(256):
        c = i << 24
        for _ in range(8):
            c = ((c << 1) ^ 0x04C11DB7) if c & 0x80000000 else (c << 1)
        table.append(c & 0xFFFFFFFF)
    return table


_CRC_TABLE = _crc_table()


def posix_cksum(data):
    """The POSIX cksum CRC (what `cksum` prints first): CRC-32/CKSUM over the data and its length."""
    crc = 0
    for b in data:
        crc = ((crc << 8) & 0xFFFFFFFF) ^ _CRC_TABLE[((crc >> 24) ^ b) & 0xFF]
    n = len(data)
    while n:
        crc = ((crc << 8) & 0xFFFFFFFF) ^ _CRC_TABLE[((crc >> 24) ^ (n & 0xFF)) & 0xFF]
        n >>= 8
    return (~crc) & 0xFFFFFFFF


def installed_sums(nbt, targets):
    """{target: (crc, size)} of the files already on the head unit, from one `cksum` call. Empty when the head unit has
    no cksum or its output is not the POSIX form: then every file is written, as before."""
    code, out, _ = nbt.run('cksum ' + ' '.join("'%s'" % t for t in targets) + ' 2>/dev/null', check=False)
    sums = {}
    for line in out.decode('utf-8', 'replace').splitlines():
        parts = line.split(None, 2)
        if len(parts) == 3 and parts[0].isdigit() and parts[1].isdigit():
            sums[parts[2]] = (int(parts[0]), int(parts[1]))
    return sums


def load_manifest():
    directory = payload_dir()
    manifest_path = directory / 'manifest.json'
    if not manifest_path.exists():
        raise InstallError(tr('payload_missing') + str(manifest_path))
    manifest = json.loads(manifest_path.read_text(encoding='utf-8'))
    for entry in manifest['files']:
        data = (directory / entry['source']).read_bytes()
        if hashlib.sha256(data).hexdigest() != entry['sha256']:
            raise InstallError(tr('payload_damaged') + entry['source'])
        entry['data'] = data
    return manifest


def entry_menu():
    """The iDrive menu the payload's entry lands in, read from its pluginApp.

    Both builds ship the same program set and differ only in where the entry sits: "Multimedia" (application 1) or
    "OnlineServices" (application 7, ConnectedDrive). The completion text must name the menu this payload really uses,
    otherwise a driver looks in the wrong menu. Unknown or missing values fall back to Multimedia, which was the only
    value before the ConnectedDrive build existed.
    """
    directory = payload_dir()
    xml = directory / 'plugin' / 'NbtAndroidAuto.xml'
    try:
        text = xml.read_text(encoding='utf-8')
    except OSError:
        return tr('menu_multimedia')
    match = re.search(r'<pluginApp\s+applicationType="([^"]+)"', text)
    kind = match.group(1) if match else ''
    if kind == 'OnlineServices':
        return tr('menu_connecteddrive')
    return tr('menu_multimedia')


# ---- ported from the 2026.12.08 汉化版 installer -----------------------------------
def patch_menu(data, menu, weight):
    """Rewrites the plugin description's applicationType and applicationWeight.

    'connected' pins the entry under ConnectedDrive (OnlineServices), 'media' under Multimedia. The weight orders it
    inside that menu: a larger number sorts further down. Only the first occurrence is replaced (count=1), exactly as
    the original does.
    """
    if not isinstance(data, (bytes, bytearray)):
        return data
    wanted = b'applicationType="%s"' % (b'Multimedia' if menu == 'media' else b'OnlineServices')
    text = re.sub(rb'applicationType="\w+"', wanted, data, count=1)
    if weight:
        text = re.sub(rb'applicationWeight="\d+"', b'applicationWeight="%d"' % int(weight), text, count=1)
    return text


def plugin_dirs():
    """Where extension plugins are looked for: the packaged folder first, then the one next to the exe.

    A folder next to the exe wins for the same id, so a plugin can be dropped in without repacking the installer.
    """
    if getattr(sys, 'frozen', False):
        external = Path(sys.executable).resolve().parent / PLUGINS_SUBDIR
    else:
        external = Path(__file__).resolve().parent / PLUGINS_SUBDIR
    return [payload_dir() / PLUGINS_SUBDIR, external]


def _read_plugin_dir(directory):
    """Every <id>/plugin.json in one folder, parsed and with its file hashes checked."""
    found = []
    if not directory.is_dir():
        return found
    for item in sorted(directory.iterdir()):
        spec = item / 'plugin.json'
        if not item.is_dir() or not spec.is_file():
            continue
        try:
            desc = json.loads(spec.read_text(encoding='utf-8'))
        except Exception as exc:
            raise InstallError(tr('plugin_read') % (str(spec), exc))
        desc.setdefault('id', item.name)
        desc.setdefault('target', PLUGINS_ROOT + '/' + desc['id'])
        name = desc.get('name') or desc['id']
        files = desc.get('files') or []
        if not files:
            raise InstallError(tr('plugin_empty') % name)
        if not str(desc['target']).startswith(PLUGINS_ROOT + '/'):
            raise InstallError(tr('plugin_outside') % (name, desc['target'], PLUGINS_ROOT))
        if '..' in str(desc['target']).split('/'):
            raise InstallError(tr('plugin_outside') % (name, desc['target'], PLUGINS_ROOT))
        entries = []
        for entry in files:
            source = item / entry['source']
            data = source.read_bytes()
            want = entry.get('sha256')
            if want and hashlib.sha256(data).hexdigest() != want:
                raise InstallError(tr('plugin_damaged') % str(source))
            target = entry.get('target') or (desc['target'] + '/' + Path(entry['source']).name)
            if not str(target).startswith(str(desc['target'])):
                raise InstallError(tr('plugin_outside') % (name, target, desc['target']))
            entries.append({'target': target, 'mode': str(entry.get('mode', '644')), 'data': data})
        found.append({'id': desc['id'], 'name': name, 'target': desc['target'], 'files': entries})
    return found


def load_plugins():
    """All extension plugins, the packaged folder first and the one next to the exe overriding it by id."""
    merged = {}
    for directory in plugin_dirs():
        for desc in _read_plugin_dir(directory):
            merged[desc['id']] = desc
    return list(merged.values())


def versions(nbt, log, root=''):
    """What the head unit is: software versions and its clock.

    Only reads. Most "menu entry missing" reports came without the NBT version, and a clock at 1 January
    makes Android Auto's TLS handshake fail, which looks like a random drop.
    """
    # The script contains shell percent-forms (date +%Y); substitute the root with replace(), never with % formatting.
    script = ("echo '@date `date`'; echo '@year `date +%Y`'; "
              "echo '--- sloginfo: Application Version'; sloginfo 2>/dev/null | grep 'Application Version' | sed 3q; "
              "echo '--- /opt/hmi/data/ro/version.txt'; cat '@ROOT@/opt/hmi/data/ro/version.txt' 2>&1")
    code, out, _ = nbt.run(script.replace('@ROOT@', root), check=False)
    text = out.decode('utf-8', 'replace')
    found = {'nbt': '', 'hmi': '', 'date': '', 'year': ''}
    for line in text.splitlines():
        line = line.strip()
        m = re.match(r'Application Version:\s*(\S+)', line)
        if m and not found['nbt']:
            found['nbt'] = m.group(1)
        m = re.match(r'@year\s+(\d+)', line)
        if m:
            found['year'] = m.group(1)
        m = re.match(r'@date\s+(.+)', line)
        if m:
            found['date'] = m.group(1).strip()
    m = re.search(r'version\.txt\n(.*?)(?:\n---|\Z)', text, re.S)
    if m:
        first = m.group(1).strip().splitlines()
        if first:
            found['hmi'] = first[0].strip()
    log(tr('nbt_version') + (found['nbt'] or tr('version_unknown')))
    log(tr('hmi_version') + (found['hmi'] or tr('version_unknown')))
    log(tr('nbt_clock') + (found['date'] or tr('version_unknown')))
    if found['year'] and found['year'] not in ('2000', '2001', '1970'):
        pass
    elif found['date']:
        log(tr('clock_warning') % found['date'])
    return found


def stored_gateway(nbt, root=''):
    """The gateway address the package stored on the head unit ('' if none)."""
    _, out, _ = nbt.run("cat '%s%s/gateway' 2>/dev/null" % (root, RT_DIR), check=False)
    return out.decode('ascii', 'replace').strip()


def reset_head_unit(gateway, timeout=5.0):
    """Restart the head unit from this computer: UDS 11 01 (hardReset) to 0x63 through the gateway's HSFZ port 6801.

    The packet is the one the 2026.12.08 installer used and the car accepted: HSFZ length 4, control 1, tester 0xF4,
    target 0x63, UDS 11 01.  The earlier version sent only the UDS bytes with a broken header, so the gateway never
    answered.  This works with nothing installed on the head unit.  Never /sbin/shutdown: that locks the boot until
    the battery is disconnected.
    """
    if not gateway:
        raise InstallError(tr('restart_no_gateway'))

    def exact(sock, count):
        data = b''
        while len(data) < count:
            piece = sock.recv(count - len(data))
            if not piece:
                raise ConnectionError('connection closed')
            data += piece
        return data

    request = struct.pack('>IH', 4, 0x0001) + bytes((0xF4, 0x63, 0x11, 0x01))   # tester F4 -> head unit 63
    try:
        with socket.create_connection((gateway, 6801), timeout=timeout) as sock:
            sock.settimeout(timeout)
            sock.sendall(request)
            for _ in range(8):
                length, control = struct.unpack('>IH', exact(sock, 6))
                if length < 2 or length > 256:
                    break
                body = exact(sock, length)
                if control == 0x0002:                       # the gateway's ack of our request
                    continue
                if length >= 4 and body[2:4] == b'\x51\x01':
                    return                                  # accepted, the head unit reboots
                if length >= 5 and body[2:4] == b'\x7f\x11':
                    if body[4] == 0x78:                     # responsePending
                        continue
                    raise InstallError(tr('restart_refused') % body[4])
                break
    except OSError as exc:                                  # no route, refused, timeout, closed
        raise InstallError(tr('restart_unreachable') % (gateway, exc))
    raise InstallError(tr('restart_no_answer') % gateway)


def preflight(nbt, log, root):
    code, out, _ = nbt.run('uname -s; uname -m; uname -r', check=False)
    info = out.decode('utf-8', 'replace').split()
    log(tr('system') % ' '.join(info))
    if not info or info[0] != 'QNX':
        raise InstallError(tr('not_qnx') % ' '.join(info))
    checks = [
        ("test -d '%s/var/opt/hmi/data/rw'" % root, tr('check_hmi'), True),
        ("test -x '%s/opt/mm/bin/NmeCmdLine'" % root, tr('check_nme'), True),
        ("test -f '%s/opt/mm/lib/cinemo/cinemo_classes.xml'" % root, tr('check_cinemo'), True),
        ("test -f '%s/opt/sys/lib/libsys_dsi_colibry.so.3'" % root, tr('check_dsi'), False),
        ("test -e '%s/dev/DisplayManager:0'" % root, tr('check_display'), False),
    ]
    for command, what, required in checks:
        ok = nbt.run(command, check=False)[0] == 0
        log((tr('check_ok') if ok else (tr('check_missing') if required else tr('check_warning'))) + what)
        if required and not ok:
            raise InstallError(tr('unsupported_hu') % what)
    if nbt.run('test -d /opt/hmi/ID5/data/ro/Plugins/NbtAad -o -d /var/opt/hmi/data/rw/Plugins/NbtAad',
               check=False)[0] == 0:
        log(tr('other_solution'))
    probe = root + RT_DIR + '/.write-test'
    nbt.run("mkdir -p '%s' '%s'" % (root + RT_DIR, root + PLUGIN_DIR))
    if nbt.run("touch '%s' && rm -f '%s'" % (probe, probe), check=False)[0] != 0:
        raise InstallError(tr('hmi_readonly'))


def find_gateway(nbt_host, timeout=3.0):
    """IP address of the car's gateway (ZGW), or None: HSFZ vehicle identification, a UDP broadcast to port 6811 on
    the ENET link. The page's "Restart system" sends its reset through the gateway, and the head unit cannot find it
    itself (it has no route to the broadcast address), so the installer asks from the laptop."""
    try:
        probe = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        probe.connect((nbt_host, 9))            # no packet is sent: only picks the interface towards the car
        local = probe.getsockname()[0]
        probe.close()
        sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    except OSError:
        return None
    try:
        sock.setsockopt(socket.SOL_SOCKET, socket.SO_BROADCAST, 1)
        sock.bind((local, 0))
        sock.sendto(struct.pack('>IH', 0, 0x0011),
                    ('169.254.255.255' if local.startswith('169.254.') else '255.255.255.255', 6811))
        deadline = time.monotonic() + timeout
        while time.monotonic() < deadline:
            sock.settimeout(max(0.1, deadline - time.monotonic()))
            data, sender = sock.recvfrom(512)
            # the answer: u32 length, u16 control, then "DIAGADR..BMWMAC..BMWVIN.."
            if len(data) >= 6 and b'DIAGADR' in data and sender[0] != nbt_host:
                return sender[0]
    except OSError:                             # timeout, no route, blocked by a firewall
        pass
    finally:
        sock.close()
    return None


def install(nbt, log, root='', force=False, gateway='', menu=MENU_DEFAULT,
            weight=WEIGHT_DEFAULT, knob=False):
    """Write the package to the head unit.

    This build is CarLife-only: /carlife.off is always removed so boot.sh keeps taking nbt_carlife.
    The low-load flags an older installer wrote are always removed.
    menu        'connected' (ConnectedDrive) or 'media' (Multimedia): rewrites the plugin description on the fly.
    weight      order inside that menu; None/0 keeps the payload's own value.
    knob        True writes /knob-invert (NBT_KNOB_INVERT=1 at boot), False removes it.
    """
    manifest = load_manifest()
    log(tr('package') % (manifest.get('version', '?'), len(manifest['files'])))

    # Refuse to write on top of a package of 2026.11.28 or older: different files and a different menu place.
    if not root:
        _, out, _ = nbt.run("cat '%s/VERSION' 2>/dev/null" % RT_DIR, check=False)
        old = out.decode('utf-8', 'replace').strip()
        if old and not old.startswith('1.') and old < '2026.12':
            raise InstallError(tr('old_package') % old)

    preflight(nbt, log, root)
    versions(nbt, log, root)
    nbt.run("chmod 700 '%s'" % (root + RT_DIR))
    # the manifest of the plugin goes last: the HMI must never see a half package
    files = sorted(manifest['files'], key=lambda e: e['target'].endswith('.manifest'))
    for directory in sorted({(root + e['target']).rsplit('/', 1)[0] for e in files}):
        nbt.run("mkdir -p '%s'" % directory)     # every target directory exists before the first write
    # files whose content is already on the head unit are not written again (same CRC and size as `cksum` reports;
    # --force writes everything)
    sums = {} if force else installed_sums(nbt, [root + e['target'] for e in files])
    skipped = 0
    for entry in files:
        target = root + entry['target']
        name = entry['target'].split('/')[-1]
        # the entry menu is patched in memory: what lands on the head unit is the chosen place
        data = entry['data']
        if entry['target'].endswith('/NbtAndroidAuto.xml'):
            data = patch_menu(data, menu, weight)
        if sums.get(target) == (posix_cksum(data), len(data)):
            nbt.run("chmod %s '%s'" % (entry['mode'], target))
            log(tr('same_file') % (name, len(entry['data'])))
            skipped += 1
            continue
        log(tr('write_file') % (name, len(entry['data'])))
        nbt.put(data, target, entry['mode'])
    log(tr('unchanged') % (skipped, len(files)))

    # ---- extension plugins, after the main package ------------------------------------
    plugins = load_plugins()
    if plugins:
        log((tr('plugin_section') + ': %d') % len(plugins))
    else:
        log(tr('plugin_none'))
    registry = []
    for plugin in plugins:
        name = plugin.get('name') or plugin['id']
        log(('  ' + tr('plugin_section') + ' %s: %d -> %s') % (name, len(plugin['files']), plugin['target']))
        nbt.run("mkdir -p '%s'" % (root + plugin['target']))
        for entry in plugin['files']:
            nbt.put(entry['data'], root + entry['target'], entry['mode'])
        registry.append(plugin['target'])
    registry_path = root + RT_DIR + PLUGINS_REGISTRY
    if registry:
        nbt.put(('\n'.join(registry) + '\n').encode('utf-8'), registry_path, '644')
    elif not root and nbt.run("test -e '%s'" % registry_path, check=False)[0] == 0:
        nbt.run("rm -f '%s'" % registry_path, check=False)

    # ---- CarLife is the only mode of this build: make sure nothing turns it off ----
    # boot.sh starts nbt_carlife and touches carlife.on unless /carlife.off exists, so removing that file is what
    # keeps CarLife active. Doing it here means a package that was ever switched to Android Auto comes back.
    nbt.run("rm -f '%s'" % (root + RT_DIR + CARLIFE_SWITCH), check=False)
    log(tr('carlife_on'))

    dpi = root + RT_DIR + '/vid.dpi'
    nbt.run("test -f '%s' || echo 100 > '%s'" % (dpi, dpi))
    nbt.run("rm -f '%s/disabled'" % (root + RT_DIR))

    # ---- remove the low-load flags an older installer may have written ----
    # 1.6.1 and older offered a "low load" bundle; it is gone. Removing its flags here means a car that had it on comes
    # back to 60 fps, full resolution and cluster guidance after the next install.
    for flag in LEGACY_LOWLOAD_FLAGS:
        nbt.run("rm -f '%s'" % (root + RT_DIR + '/' + flag), check=False)
    nbt.run("rm -f '%s'" % (root + RT_DIR + '/' + LEGACY_LOWLOAD_STALE), check=False)
    log(tr('lowload_removed'))

    # ---- knob direction ----
    knob_file = root + RT_DIR + KNOB_SWITCH
    if knob:
        nbt.run("touch '%s'" % knob_file)
        log(tr('knob_on'))
    else:
        nbt.run("rm -f '%s'" % knob_file, check=False)
        log(tr('knob_off'))

    # ---- the restart guard: reset it, a fresh install is the way back ----
    code, out, _ = nbt.run("cat '%s/boot.guard'" % (root + RT_DIR), check=False)
    guard = out.decode('utf-8', 'replace').strip()
    if code == 0 and guard:
        nbt.run("rm -f '%s/boot.guard'" % (root + RT_DIR), check=False)
        log(tr('guard_was') % guard)

    if any(e['target'].endswith('/nbt_reset') for e in files) and not root:
        # an address the user gave wins (it also replaces a stored one); else a stored one stays; else the search
        gateway_file = RT_DIR + '/gateway'
        if gateway:
            nbt.put((gateway + '\n').encode('ascii'), gateway_file, '644')
            log(tr('gateway_stored') % gateway)
        elif nbt.run("test -s '%s'" % gateway_file, check=False)[0] != 0:
            gateway = find_gateway(nbt.client.get_transport().getpeername()[0])
            if gateway:
                nbt.put((gateway + '\n').encode('ascii'), gateway_file, '644')
                log(tr('gateway_found') % gateway)
            else:
                log(tr('gateway_missing'))
    nbt.run("echo '%s' > '%s/VERSION'" % (manifest.get('version', '?'), root + RT_DIR))
    _, out, _ = nbt.run("ls -l '%s' '%s'" % (root + RT_DIR, root + PLUGIN_DIR), check=False)
    log(out.decode('utf-8', 'replace').rstrip())
    log(tr('menu_on') % (tr('menu_media') if menu == 'media' else tr('menu_connected')))


def uninstall(nbt, log, root=''):
    preflight_root = root + '/var/opt/hmi/data/rw'
    if nbt.run("test -d '%s'" % preflight_root, check=False)[0] != 0:
        raise InstallError(tr('hmi_dir_missing'))
    nbt.run("test -d '%s' && touch '%s/disabled'" % (root + RT_DIR, root + RT_DIR), check=False)
    if not root:
        log(tr('stopping_service'))
        nbt.run('slay -f -Q -s TERM native_service', check=False)
        nbt.run('slay -f -Q -s TERM nbt_cluster', check=False)     # hides its cluster graphics on exit
        time.sleep(3)
    # extension plugins first: the registry in RT_DIR says which extra folders this installer created
    _, out, _ = nbt.run("cat '%s%s' 2>/dev/null" % (root, RT_DIR + PLUGINS_REGISTRY), check=False)
    extra = [line.strip() for line in out.decode('utf-8', 'replace').splitlines() if line.strip()]
    for directory in extra:
        if not directory.startswith(PLUGINS_ROOT + '/'):
            continue
        nbt.run("rm -r '%s'" % (root + directory), check=False)
        log('  %s %s' % (tr('not_removed') if
                         nbt.run("test -e '%s'" % (root + directory), check=False)[0] == 0 else
                         tr('removed'), directory))
    for directory in (PLUGIN_DIR, RT_DIR):
        nbt.run("rm -r '%s'" % (root + directory), check=False)
        still = nbt.run("test -e '%s'" % (root + directory), check=False)[0] == 0
        log('  %s %s' % (tr('not_removed') if still else tr('removed'), directory))
        if still:
            raise InstallError(tr('could_not_remove') + directory)
    log(tr('done_uninstall'))


def desktop_dir():
    """The user's real Desktop folder. Windows may redirect it (OneDrive, a domain profile), so ask the shell first."""
    if sys.platform == 'win32':
        try:
            import ctypes
            shell32 = ctypes.windll.shell32
            shell32.SHGetFolderPathW.argtypes = (ctypes.c_void_p, ctypes.c_int, ctypes.c_void_p, ctypes.c_uint,
                                                 ctypes.c_wchar_p)
            shell32.SHGetFolderPathW.restype = ctypes.c_long
            folder = ctypes.create_unicode_buffer(260)
            if shell32.SHGetFolderPathW(None, 0x10, None, 0, folder) == 0 and folder.value:
                return Path(folder.value)
        except (AttributeError, OSError):
            pass
    return Path.home() / 'Desktop'


# Diagnostics are an explicit allow-list: never dump the whole runtime folder. It also contains cert.pem / key.pem,
# and a raw dump of a long session can be hundreds of MB. Logs are capped at the newest lines; small state files are
# copied as they are.
DIAG_LOG_LINES = 5000
DIAG_RUNTIME_LOGS = 5
DIAG_RUNTIME_LOG_PREFIXES = ('capture', 'carplay', 'decoder', 'nbt_decoder', 'hwvideo')
DIAG_FIXED_FILES = (
    '/fs/ram3/nbt-aa-plugin.log', '/fs/ram3/nbt-aa-boot.log', '/fs/ram3/nbt-aa-state',
    '/fs/ram3/nbt-aa-hidden', '/fs/ram3/nbt-aa-request', '/fs/ram3/nbt-aa-leave',
    '/fs/ram3/nbt-aa-show', '/fs/ram3/nbt-aa-pdc', '/fs/ram3/nbt-aa-gear',
    '/fs/ram3/nbt-aa-keyposition', '/fs/ram3/nbt-aa-hmidisplay',
    '/fs/ram3/nbt-aa-call', '/fs/ram3/nbt-aa-callinfo', '/fs/ram3/nbt-aa-phonecall',
    '/fs/ram3/nbt-aa-source', '/fs/ram3/nbt-aa-auxsource', '/fs/ram3/nbt-aa-headlights',
    '/fs/ram3/nbt-cluster.log', '/fs/ram3/nbt-cluster-6wa.log', '/fs/ram3/nbt-hud.log', '/fs/ram3/hud-82-trace.txt',
    '/fs/ram3/nbt-aa-native/native.log', '/fs/ram3/nbt-aa-native/knob.log',
    '/fs/ram3/nbt-aa-native/switch.log', '/fs/ram3/nbt-aa-native/reset.log',
    '/fs/ram3/nbt-aa-native/window.log', '/fs/ram3/nbt-aa-native/live_file.log',
    '/fs/ram3/nbt-aa-native/present.log', '/fs/ram3/nbt-aa-native/frames.log',
    '/fs/ram3/nbt-aa-native/carlife.exit', '/fs/ram3/nbt-aa-native/nav.state',
    '/fs/ram3/nbt-aa-native/reboot.required', '/fs/ram3/nbt-aa-native/decoder.hwfail',
    '/fs/ram3/nbt-aa-native/decoder.streamed', '/fs/ram3/nbt-aa-native/http.ready',
    '/fs/ram3/nbt-aa-native/decoder.argv', '/fs/ram3/nbt-aa-native/decoder.pid',
)


def _diagnostic_sources(nbt, root):
    """Remote log paths: persistent logs, fixed RAM logs and the newest session logs of each kind."""
    sources = []
    for directory in (root + RT_DIR + '/logs', root + RT_DIR + '/logs.prev', root + RT_DIR + '/snapshots'):
        code, out, _ = nbt.run("ls '%s' 2>/dev/null" % directory, check=False)
        if code == 0:
            sources += [directory + '/' + name for name in out.decode('utf-8', 'replace').splitlines() if name]
    sources += list(DIAG_FIXED_FILES)
    sources += [root + PLUGIN_DIR + name for name in ('/NbtAndroidAuto.xml', '/NbtAndroidAuto.manifest')]
    sources += [root + RT_DIR + name for name in (
        '/VERSION', '/vid.dpi', '/cluster.layout', '/cluster.utf16', '/carlife.knob-axis', '/carlife.off',
        '/knob-invert', '/gateway', '/disabled', '/decoder.30fps', '/decoder.800', '/cluster-off',
        '/gpu-watch.off', '/hold-back-off', '/decoder.novolume', '/decoder.stale')]
    runtime = '/fs/ram3/nbt-aa-native'
    command = ''.join("ls -t %s/%s-*.log 2>/dev/null | sed %dq; " %
                      (runtime, prefix, DIAG_RUNTIME_LOGS) for prefix in DIAG_RUNTIME_LOG_PREFIXES)
    _, out, _ = nbt.run(command, check=False)
    sources += [name for name in out.decode('utf-8', 'replace').splitlines() if name]
    return list(dict.fromkeys(sources))


def _diagnostic_commands(root):
    """Generated text files: the facts needed for a connection failure that the service logs do not contain."""
    package = root + RT_DIR
    plugin = root + PLUGIN_DIR
    return {
        'system/overview.txt': (
            "date; uname -a; echo '--- package'; ls -l '%s' '%s' 2>&1; "
            "echo '--- disk'; df -k /fs/ram3 '%s' 2>&1" % (package, plugin, package)),
        'system/versions.txt': (
            "echo \"@date `date`\"; echo \"@year `date +%Y`\"; "
            "echo '--- sloginfo: Application Version'; sloginfo 2>/dev/null | grep 'Application Version' | sed 3q; "
            "echo '--- /opt/hmi/data/ro/version.txt'; cat '@ROOT@/opt/hmi/data/ro/version.txt' 2>&1"
        ).replace('@ROOT@', root),
        'system/pidin.txt': "pidin arg 2>&1",
        'system/usb.txt': "usb 2>&1",
        'system/usb-devices.txt': "ls -l /dev 2>&1 | grep -e usb -e USB -e oap -e OAP -e umass -e UMASS",
        'system/slog-tail.txt': "sloginfo 2>&1 | tail -3000",
        # The filtered copy survives a large system log and puts the phone / service events together.
        'system/slog-connection.txt': (
            "sloginfo 2>&1 | grep -e usb -e USB -e Usb -e carlife -e CarLife -e CARLIFE -e native_service "
            "-e nbt_carlife -e nbt_carplay -e oneplus -e AOA -e aoa -e accessory -e Accessory -e devu -e io-usb "
            "| tail -3000"),
    }


def save_logs(nbt, log, target_zip, root=''):
    """Write one read-only diagnostic ZIP. No certificate or private key is read; every command uses check=False so
    one missing log or utility cannot abort the bundle."""
    target = Path(target_zip)
    target.parent.mkdir(parents=True, exist_ok=True)
    temporary = target.with_name(target.name + '.tmp')
    count = 0
    try:
        with zipfile.ZipFile(temporary, 'w', zipfile.ZIP_DEFLATED) as archive:
            for path in _diagnostic_sources(nbt, root):
                code, data, _ = nbt.run("tail -%d '%s' 2>/dev/null" % (DIAG_LOG_LINES, path), check=False)
                if code == 0:
                    archive.writestr(path.lstrip('/'), data)
                    count += 1
            for name, command in _diagnostic_commands(root).items():
                _, data, _ = nbt.run(command, check=False)
                archive.writestr(name, data)
                count += 1
            archive.writestr(
                'README.txt',
                'NBT diagnostic bundle\n'
                'Generated: %s\n\n'
                'Read-only collection from the head unit. It can contain vehicle, phone, Bluetooth and location '
                'identifiers from system logs; check it before sharing publicly.\n'
                'Certificates and private keys are not collected.\n' % time.strftime('%Y-%m-%d %H:%M:%S'))
            count += 1
        os.replace(temporary, target)
    finally:
        if temporary.exists():
            temporary.unlink()
    log(tr('logs_saved') % (count, target))


def reboot(nbt, log):
    """Reboot the head unit as the page's "Restart system" does: nbt_reset (UDS 11 01 through the car's gateway, the
    address from the package's gateway file). QNX's "shutdown -S reboot" crashed the HMI instead (car 2026-11-30).
    The SSH connection ends with the reboot, so a closed channel counts as done; an exit code as failure (127 no
    nbt_reset, 1 gateway not reachable, 2 reset refused, 3 no answer)."""
    log(tr('rebooting'))
    transport = nbt.client.get_transport()
    channel = transport.open_session(timeout=20)
    channel.exec_command("R='%s'; test -x $R/nbt_reset || exit 127; LD_LIBRARY_PATH=/opt/sys/lib:/lib:/usr/lib "
                         "$R/nbt_reset `cat $R/gateway 2>/dev/null`" % RT_DIR)
    deadline = time.monotonic() + 30
    while time.monotonic() < deadline:
        if channel.exit_status_ready():
            code = channel.recv_exit_status()
            if code != 0:
                err = channel.recv_stderr(65536) if channel.recv_stderr_ready() else b''
                out = channel.recv(65536) if channel.recv_ready() else b''
                raise InstallError(tr('nbt_reset_failed') % (code, (out + err).decode('utf-8', 'replace')))
            break
        if channel.closed or not transport.is_active():
            break
        time.sleep(0.1)
    log(tr('rebooted'))


def checked_gateway(text):
    """The gateway field as an IPv4 address, '' if empty; InstallError if it is something else (it goes into a file
    the head unit's page passes to a program)."""
    text = text.strip()
    if not text:
        return ''
    try:
        return str(ipaddress.IPv4Address(text))
    except ValueError:
        raise InstallError(tr('gateway_bad') % text)


# --------------------------------------------------------------------------------------------------------------------
def run_cli(args):
    if paramiko is None:
        sys.exit(tr('no_paramiko'))
    if getattr(args, 'payload', None):
        # the hidden --payload lets the release exe install a payload that is not the bundled one
        globals()['PAYLOAD_OVERRIDE'] = Path(args.payload)
    if args.cli == 'plugins':
        plugins = load_plugins()
        if not plugins:
            print(tr('plugin_none'))
        for plugin in plugins:
            print('%s (%s): %d -> %s' % (plugin.get('name') or plugin['id'], plugin['id'],
                                         len(plugin['files']), plugin['target']))
        return
    if args.cli == 'credits':
        print(CREDITS)
        return
    password = None if args.key else (DEFAULT_PASSWORD or getpass.getpass('%s %s@%s: ' % (tr('password'), args.user, args.host)))
    nbt = Nbt(args.host, args.port, args.user, password=password, key_file=args.key)
    try:
        if args.cli == 'logs':
            save_logs(nbt, print, args.output or 'nbt-aa-logs-%s.zip' % time.strftime('%Y%m%d-%H%M%S'),
                      args.root)
        elif args.cli == 'install':
            install(nbt, print, args.root, force=args.force, gateway=checked_gateway(args.gateway),
                    menu=getattr(args, 'menu', MENU_DEFAULT),
                    weight=getattr(args, 'weight', WEIGHT_DEFAULT),
                    knob=getattr(args, 'knob', 'normal') == 'invert')
        elif args.cli == 'reboot':
            reboot(nbt, print)
        elif args.cli == 'restart':
            gateway = checked_gateway(args.gateway) or stored_gateway(nbt, args.root)
            if not gateway and not args.root:
                gateway = find_gateway(nbt.client.get_transport().getpeername()[0])
            if not gateway:
                raise InstallError(tr('restart_no_gateway'))
            print(tr('restart_sending') % gateway)
            reset_head_unit(gateway)
            print(tr('done_restart'))
        else:
            uninstall(nbt, print, args.root)
    finally:
        nbt.close()


def run_gui(args):
    import tkinter as tk
    from tkinter import font as tkfont, messagebox

    # A crisp window on a scaled display: without this Windows stretches the whole window as a bitmap and the text
    # turns soft (the 200 % laptop this was written on). Must come before the first Tk object.
    scale = 1.0
    if sys.platform == 'win32':
        try:
            import ctypes
            ctypes.windll.shcore.SetProcessDpiAwareness(2)
        except Exception:
            pass

    root = tk.Tk()
    if sys.platform == 'win32':
        try:
            import ctypes
            scale = max(1.0, ctypes.windll.user32.GetDpiForWindow(root.winfo_id()) / 96.0)
        except Exception:
            scale = 1.0

    def px(value):
        """A pixel at 96 dpi -> a pixel on this display."""
        return int(round(value * scale))

    # the palette: the car's blue for what you act on, the brake calipers' orange as the one accent,
    # the charcoal of a dark instrument cluster behind it
    BG = '#0E1116'
    PANEL = '#0A0D11'
    FIELD = '#161B22'
    LINE = '#252C37'
    TEXT = '#E8ECF1'
    DIM = '#7C8796'
    BLUE = '#2563EB'
    BLUE_HI = '#3B82F6'
    ORANGE = '#F97316'
    DANGER = '#F87171'
    LOG_TEXT = '#B8C0CC'

    root.title(APP_NAME)
    root.configure(bg=BG)
    # the display this was built for is 1440x900 at 200 %: about 700x450 logical pixels, and the window has to fit.
    # The size is set from the work area (the screen without the taskbar), so a bigger one only shrinks the log.
    work_w, work_h = root.winfo_screenwidth(), root.winfo_screenheight()
    if sys.platform == 'win32':
        try:
            import ctypes
            rect = ctypes.wintypes.RECT() if hasattr(ctypes, 'wintypes') else None
            class _R(ctypes.Structure):
                _fields_ = [('l', ctypes.c_long), ('t', ctypes.c_long), ('r', ctypes.c_long), ('b', ctypes.c_long)]
            r = _R()
            ctypes.windll.user32.SystemParametersInfoW(0x0030, 0, ctypes.byref(r), 0)   # SPI_GETWORKAREA
            work_w, work_h = r.r - r.l, r.b - r.t
        except Exception:
            pass
    # in a DPI-aware process these are physical pixels: the window's size must not be multiplied by the scale again.
    # 760 instead of 700 leaves room for the switch row ported from the 汉化版.
    win_w = min(px(1000), work_w - px(40))
    win_h = min(px(760), work_h - px(40))
    root.geometry('%dx%d' % (win_w, win_h))
    root.minsize(px(620), px(420))

    latin = 'Bahnschrift SemiBold' if sys.platform == 'win32' else 'Helvetica'
    body = 'Microsoft YaHei UI' if sys.platform == 'win32' else 'Helvetica'
    mono = 'Consolas' if sys.platform == 'win32' else 'Courier'
    f_title = tkfont.Font(family=latin, size=15)
    f_label = tkfont.Font(family=body, size=9)
    f_field = tkfont.Font(family=mono, size=10)
    f_button = tkfont.Font(family=body, size=9)
    f_log = tkfont.Font(family=mono, size=8)
    f_small = tkfont.Font(family=body, size=8)

    outer = tk.Frame(root, bg=BG)
    outer.pack(fill='both', expand=True, padx=px(18), pady=px(14))

    # ---- the car, in the dark: the one thing the window is remembered for ------------------------
    head = tk.Frame(outer, bg=BG)
    head.pack(fill='x')
    image = None
    # Kept as it always was: the picture that matches the display's scaling (sharp on a 200 % screen too).
    for pct in (200, 175, 150, 125, 100):
        path = ui_asset('car_%d.png' % pct)
        if path.is_file() and abs(pct / 100.0 - scale) < 0.13:
            try:
                image = tk.PhotoImage(file=str(path))
            except Exception:
                image = None
            break
    if image is not None:
        shot = tk.Label(head, image=image, bg=BG, bd=0)
        shot.image = image          # keep a reference: Tk does not own it
        shot.pack(side='left')
    else:
        tk.Frame(head, bg=BG, width=px(300), height=px(127)).pack(side='left')

    brand = tk.Frame(head, bg=BG)
    brand.pack(side='left', fill='x', expand=True, padx=(px(16), 0))
    tk.Label(brand, text=APP_NAME, font=f_title, fg=TEXT, bg=BG, anchor='w').pack(fill='x')
    version = ''
    try:
        manifest = json.loads((payload_dir() / 'manifest.json').read_text(encoding='utf-8'))
        version = '%s  ·  %d %s' % (manifest.get('version', '?'), len(manifest['files']), tr('files'))
    except Exception:
        manifest = None
    if version:
        tk.Label(brand, text=version, font=f_small, fg=DIM, bg=BG, anchor='w').pack(fill='x', pady=(px(4), 0))
    tk.Label(brand, text=tr('intro'), font=f_small, fg=DIM, bg=BG, anchor='w', justify='left',
             wraplength=px(340)).pack(fill='x', pady=(px(10), 0))
    tk.Frame(outer, bg=ORANGE, height=max(2, px(2))).pack(fill='x', pady=(px(12), 0))

    # ---- the connection: two columns, so five fields take two rows --------------------------------
    form = tk.Frame(outer, bg=BG)
    form.pack(fill='x', pady=(px(12), 0))
    form.columnconfigure(1, weight=1)
    form.columnconfigure(3, weight=1)
    fields = {}
    pairs = [('host', args.host, ''), ('port', str(args.port), ''), ('user', args.user, ''),
             ('password', DEFAULT_PASSWORD, '*')]
    for row, (key, default, show) in enumerate(pairs):
        column = 0 if row < 2 else 2
        line = row if row < 2 else row - 2
        # the label column takes the width it needs: a fixed width cut "NBT 的 IP 地址" short
        tk.Label(form, text=tr(key), font=f_label, fg=DIM, bg=BG, anchor='w').grid(
            row=line, column=column, sticky='w', pady=px(4), padx=(0, px(8)))
        box = tk.Frame(form, bg=LINE, padx=1, pady=1)
        box.grid(row=line, column=column + 1, sticky='ew', pady=px(4), padx=(0, px(16)))
        var = tk.StringVar(value=default)
        tk.Entry(box, textvariable=var, show=show, font=f_field, bg=FIELD, fg=TEXT, insertbackground=TEXT,
                 relief='flat', bd=0, highlightthickness=0).pack(fill='x', padx=px(8), pady=px(5))
        fields[key] = var

    # the gateway: its own full-width row, with the search next to it
    gate = tk.Frame(outer, bg=BG)
    gate.pack(fill='x', pady=(px(4), 0))
    tk.Label(gate, text=tr('gateway'), font=f_label, fg=DIM, bg=BG, anchor='w').pack(side='left')
    tk.Label(gate, text=tr('gateway_hint'), font=f_small, fg=DIM, bg=BG, anchor='w').pack(side='left', padx=(px(6), 0))
    box = tk.Frame(gate, bg=LINE, padx=1, pady=1)
    box.pack(side='left', fill='x', expand=True, padx=(px(10), px(10)))
    fields['gateway'] = tk.StringVar(value=args.gateway)
    tk.Entry(box, textvariable=fields['gateway'], font=f_field, bg=FIELD, fg=TEXT, insertbackground=TEXT,
             relief='flat', bd=0, highlightthickness=0).pack(fill='x', padx=px(8), pady=px(5))

    widgets = []

    def button(parent, text, command, primary=False, danger=False):
        b = tk.Button(parent, text=text, command=command, font=f_button, relief='flat', bd=0,
                      cursor='hand2', padx=px(14), pady=px(6),
                      bg=BLUE if primary else FIELD, fg=TEXT if not danger else DANGER,
                      activebackground=BLUE_HI if primary else LINE,
                      activeforeground=TEXT if not danger else DANGER, highlightthickness=0)
        b.bind('<Enter>', lambda _e: b.configure(bg=BLUE_HI if primary else LINE))
        b.bind('<Leave>', lambda _e: b.configure(bg=BLUE if primary else FIELD))
        widgets.append(b)
        return b

    messages = queue.Queue()

    def log(text):
        messages.put(str(text))

    def do_search():
        host = fields['host'].get().strip()
        for widget in widgets:
            widget.configure(state='disabled')
        log(tr('gateway_searching'))

        def work():
            found = find_gateway(host)
            if found:
                messages.put('\0gateway ' + found)
                log(tr('gateway_search_found') % found)
            else:
                log(tr('gateway_search_none'))
            messages.put('\0done')

        threading.Thread(target=work, daemon=True).start()

    button(gate, tr('gateway_search'), do_search).pack(side='left')

    # ---- the switches, ported from the 2026.12.08 汉化版 -------------------------------------------
    # The checkboxes get a row of their own and the entry menu sits below them: side by side they need more width than
    # a 200 % display leaves for the window (the check button alone asks for 680 physical pixels here). Everything
    # here is written on the head unit as a flag file (or a rewritten plugin description) and takes effect at boot.
    switches = tk.Frame(outer, bg=BG)
    switches.pack(fill='x', pady=(px(10), 0))

    def check(parent, text, default):
        var = tk.BooleanVar(value=default)
        box = tk.Checkbutton(parent, text=text, variable=var, font=f_small, fg=TEXT, bg=BG,
                             activebackground=BG, activeforeground=TEXT, selectcolor=FIELD,
                             anchor='w', justify='left', bd=0, highlightthickness=0, cursor='hand2')
        box.pack(fill='x', anchor='w')
        return var

    knob_var = check(switches, tr('knob_mode'), False)

    menu_row = tk.Frame(outer, bg=BG)
    menu_row.pack(fill='x', pady=(px(6), 0))
    tk.Label(menu_row, text=tr('menu_label'), font=f_label, fg=DIM, bg=BG, anchor='w').pack(side='left')
    menu_label_var = tk.StringVar(value=tr('menu_connected'))
    menu_choices = {tr('menu_connected'): 'connected', tr('menu_media'): 'media'}
    menu_box = tk.OptionMenu(menu_row, menu_label_var, *menu_choices.keys())
    menu_box.configure(font=f_small, bg=FIELD, fg=TEXT, activebackground=LINE, activeforeground=TEXT,
                       relief='flat', bd=0, highlightthickness=0, anchor='w', width=16)
    menu_box['menu'].configure(font=f_small, bg=FIELD, fg=TEXT, activebackground=BLUE, activeforeground=TEXT)
    menu_box.pack(side='left', padx=(px(10), 0))

    actions = tk.Frame(outer, bg=BG)
    actions.pack(fill='x', pady=(px(12), 0))

    def do_uninstall():
        if messagebox.askyesno(APP_NAME, tr('confirm_uninstall')):
            start('uninstall')

    def do_logs():
        target = desktop_dir() / ('nbt-aa-logs-%s.zip' % time.strftime('%Y%m%d-%H%M%S'))
        start('logs', str(target))

    def do_restart():
        if messagebox.askyesno(APP_NAME, tr('confirm_restart')):
            start('restart')

    def do_credits():
        window = tk.Toplevel(root)
        window.title(tr('credits'))
        window.configure(bg=PANEL)
        window.geometry('%dx%d' % (px(620), px(300)))
        text = tk.Text(window, font=f_small, bg=PANEL, fg=LOG_TEXT, relief='flat', bd=0,
                       padx=px(12), pady=px(10), wrap='word', highlightthickness=0)
        text.insert('1.0', CREDITS)
        text.configure(state='disabled')
        text.pack(fill='both', expand=True)
        tk.Button(window, text='OK', command=window.destroy, font=f_button, relief='flat', bd=0,
                  bg=FIELD, fg=TEXT, padx=px(20), pady=px(6)).pack(pady=(0, px(10)))

    button(actions, tr('install'), lambda: start('install'), primary=True).pack(side='left')
    button(actions, tr('uninstall'), do_uninstall, danger=True).pack(side='left', padx=(px(8), 0))
    button(actions, tr('restart'), do_restart).pack(side='left', padx=(px(8), 0))
    button(actions, tr('logs'), do_logs).pack(side='left', padx=(px(8), 0))
    button(actions, tr('credits'), do_credits).pack(side='left', padx=(px(8), 0))
    tk.Label(actions, text=tr('author') % AUTHOR, font=f_small, fg=DIM, bg=BG, anchor='e').pack(
        side='right')

    # ---- the log fills what is left --------------------------------------------------------------
    logbox = tk.Frame(outer, bg=LINE, padx=1, pady=1)
    logbox.pack(fill='both', expand=True, pady=(px(12), 0))
    inner = tk.Frame(logbox, bg=PANEL)
    inner.pack(fill='both', expand=True)
    output = tk.Text(inner, height=6, state='disabled', font=f_log, bg=PANEL, fg=LOG_TEXT,
                     relief='flat', bd=0, padx=px(10), pady=px(8), wrap='word',
                     highlightthickness=0, insertbackground=LOG_TEXT)
    output.pack(side='left', fill='both', expand=True)
    bar = tk.Scrollbar(inner, command=output.yview, bg=FIELD, troughcolor=PANEL,
                       activebackground=LINE, bd=0, highlightthickness=0, width=px(10))
    bar.pack(side='right', fill='y')
    output.configure(yscrollcommand=bar.set)

    def pump():
        while not messages.empty():
            item = messages.get()
            if item == '\0done':
                for widget in widgets:
                    widget.configure(state='normal')
                continue
            if item.startswith('\0gateway '):
                fields['gateway'].set(item.split(' ', 1)[1])
                continue
            output.configure(state='normal')
            output.insert('end', item + '\n')
            output.see('end')
            output.configure(state='disabled')
        root.after(100, pump)

    def start(action, extra=None):
        if paramiko is None:
            messagebox.showerror(tr('error'), tr('no_paramiko'))
            return
        try:
            port = int(fields['port'].get())
        except ValueError:
            messagebox.showerror(tr('error'), tr('port_invalid'))
            return
        host, user, password = fields['host'].get().strip(), fields['user'].get().strip(), fields['password'].get()
        try:
            gateway = checked_gateway(fields['gateway'].get())
        except InstallError as exc:
            messagebox.showerror(tr('error'), str(exc))
            return
        for widget in widgets:
            widget.configure(state='disabled')
        log('--- ' + time.strftime('%H:%M:%S') + ' ' + tr('busy'))

        def work():
            nbt = None
            try:
                if action == 'restart':
                    # Straight to the gateway, like the reference installer: no SSH login is needed for this path.
                    target = gateway
                    if not target and not args.root:
                        log(tr('gateway_searching'))
                        target = find_gateway(host)
                        if target:
                            messages.put('\0gateway ' + target)
                    if not target:
                        nbt = Nbt(host, port, user, password=password or None, key_file=args.key, log=log)
                        target = stored_gateway(nbt, args.root)
                    if not target:
                        raise InstallError(tr('restart_no_gateway'))
                    log(tr('restart_sending') % target)
                    reset_head_unit(target)
                    log(tr('done_restart'))
                    return
                nbt = Nbt(host, port, user, password=password or None, key_file=args.key, log=log)
                if action == 'logs':
                    save_logs(nbt, log, extra, args.root)
                elif action == 'install':
                    install(nbt, log, args.root, gateway=gateway,
                            menu=menu_choices.get(menu_label_var.get(), MENU_DEFAULT),
                            weight=WEIGHT_DEFAULT,
                            knob=bool(knob_var.get()))
                else:
                    uninstall(nbt, log, args.root)
            except InstallError as exc:
                log('%s: %s' % (tr('error'), exc))
            except Exception as exc:  # unexpected: show it instead of dying silently
                log('%s: %s: %s' % (tr('error'), type(exc).__name__, exc))
            finally:
                if nbt:
                    nbt.close()
                messages.put('\0done')

        threading.Thread(target=work, daemon=True).start()

    if manifest is not None:
        log(tr('package_line') % (manifest.get('version', '?'), len(manifest['files'])))
    else:
        try:
            manifest = json.loads((payload_dir() / 'manifest.json').read_text(encoding='utf-8'))
            log(tr('package_line') % (manifest.get('version', '?'), len(manifest['files'])))
        except Exception as exc:
            log(tr('payload_error') % (tr('error'), exc))
    if paramiko is None:
        log(tr('no_paramiko'))
    # the size is set here, after the widgets exist: set earlier, the content's own size wins. win_w/win_h already
    # carry the correction for a display that scaled the window down (see the top of run_gui).
    root.geometry('%dx%d' % (win_w, win_h))
    pump()
    root.mainloop()


def make_console_safe():
    """A Windows console is usually GBK; a character such as 㫨 (U+3AE8) is not in it. Replace unencodable
    characters instead of letting a --cli print die with UnicodeEncodeError. The GUI is unaffected (Tk is Unicode)."""
    for stream in (sys.stdout, sys.stderr):
        try:
            stream.reconfigure(errors='replace')
        except (AttributeError, ValueError, OSError):
            pass


def main():
    make_console_safe()
    parser = argparse.ArgumentParser(description='%s - %s' % (APP_NAME, tr('cli_description')))
    parser.add_argument('--cli', choices=['install', 'uninstall', 'logs', 'reboot', 'restart', 'credits', 'plugins'],
                        help=tr('cli_help'))
    parser.add_argument('--host', default=DEFAULT_HOST, help=tr('cli_host'))
    parser.add_argument('--port', type=int, default=22)
    parser.add_argument('--user', default='root')
    parser.add_argument('--output', help=tr('cli_output'))
    parser.add_argument('--force', action='store_true', help=tr('cli_force'))
    parser.add_argument('--gateway', default='', help=tr('cli_gateway'))
    parser.add_argument('--lang', choices=['de', 'en', 'zh'], default='', help=tr('cli_lang'))
    # ported from the 2026.12.08 汉化版
    parser.add_argument('--menu', choices=['connected', 'media'], default=MENU_DEFAULT, help=tr('cli_menu'))
    parser.add_argument('--weight', type=int, default=WEIGHT_DEFAULT, help=tr('cli_weight'))
    parser.add_argument('--knob', choices=['normal', 'invert'], default='normal', help=tr('cli_knob'))
    # development only: key login and installing below a test directory (e.g. in a QNX build VM)
    parser.add_argument('--key', help=argparse.SUPPRESS)
    parser.add_argument('--root', default='', help=argparse.SUPPRESS)
    # hidden: install a payload that is not the bundled one (a locally rebuilt package)
    parser.add_argument('--payload', help=argparse.SUPPRESS)
    args = parser.parse_args()
    if args.cli:
        try:
            run_cli(args)
        except InstallError as exc:
            sys.exit('%s: %s' % (tr('error'), exc))
    else:
        run_gui(args)


if __name__ == '__main__':
    main()
