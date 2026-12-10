"""Build the local NbtAndroidAuto plugin package (XML, manifest, text/image zips). Never installs anything.
Usage: python make_aa_entry_resources.py <output-dir> [--lang de|en|zh]   (libNbtAndroidAuto.so is built separately in the QNX VM)
Text ids 2..9 are the status lines (50..56: the settings pages; checkbox texts are in the XML) the plugin switches between (aa_entry_plugin.cpp kTxt*).
--lang / NBT_MENU_LANG: put one language into every language file (default: German for de, Chinese for zh*, English for the rest);
NBT_MENU_ENCODING: utf-8 (default) or gb18030."""
from pathlib import Path
import os
import shutil
import sys
import zipfile
import xml.etree.ElementTree as ET

source = Path(__file__).resolve().parent
output = Path(sys.argv[1]).resolve()
output.mkdir(parents=True, exist_ok=True)
for name in ('NbtAndroidAuto.xml', 'NbtAndroidAuto.manifest'):
    ET.parse(source / name)
    shutil.copyfile(source / name, output / name)
# keep every line short: the page shows about 25 characters per line (car 2026-11-08)
GERMAN = {
    1: 'CarPlay / CarLife',
    2: 'Telefon per USB verbinden',
    3: 'Kein Telefon verbunden',
    4: 'Wird gestartet ...',
    5: 'Geraet verbunden',   # session running (back since 2026-12-04, user; a space 2026-11-30 to 12-04)
    6: 'Telefon neu anstecken',
    7: 'Geraet nicht unterstuetzt',
    8: 'Dienst laeuft nicht',
    9: 'Nur das Telefon anstecken',
    10: 'Bildmodus',
    11: 'Split screen',
    12: 'Full width',
    13: 'Tipp: 16:9 + Split-Screen',
    14: 'Breitbild: etwas weicher',
    15: 'Wechsel: Telefon abziehen',
    16: 'Split screen (aktiv)',
    17: 'Full width (aktiv)',
    18: 'Bildmodus gespeichert',
    19: 'Dienst neu starten',
    20: 'Dienst startet neu',
    21: 'System neu starten',
    22: 'Head Unit jetzt neu starten?',
    23: 'Jetzt neu starten',
    24: 'Startet neu ...',
    25: 'Erst 30 s nach dem Start',
    26: 'Neustart laeuft bereits',
    27: 'Seite erneut oeffnen',
    28: 'Gateway nicht erreichbar',
    29: 'Neustart abgelehnt',
    30: 'Keine Antwort vom Gateway',
    31: 'Start at boot: on',
    32: 'Start at boot: off',
    33: 'Setting saved',
    34: 'Start at boot',
    35: 'Show widget at startup: on',
    36: 'Show widget at startup: off',
    37: 'Show widget at startup',
    38: 'Decoder: Software',
    39: 'Decoder: Hardware',
    40: 'Decoder',
    41: 'Widget size: Full width',
    42: 'Widget size: Small',
    43: 'Widget size: Trip only',
    44: 'Widget size: Car only',
    45: 'Widget size',
    46: 'Bitte System neu starten',
    50: 'Einstellungen',
    51: 'Erweitert',
    52: 'Zuruecksetzen',
    53: 'Alle Werte zuruecksetzen?',
    54: 'Ja',
    55: 'Nein',
    56: 'Neustart',
    57: 'CarPlay',
    58: 'CarLife',
    59: 'Audio hoeren',
    60: 'CarPlay hoeren',
    61: 'CarLife hoeren',
    62: 'CarPlay Einstellungen',
    63: 'CarLife Einstellungen',
    64: 'NAV zu CarPlay / CarLife',
    65: 'NAV zu CarPlay',
    66: 'NAV zu CarLife',
    67: 'OPTION druecken fuer',
    68: 'CarPlay Einstellungen.',
    69: 'CarLife Einstellungen.',
    79: 'CarPlay / CarLife Einstellungen.',
}
ENGLISH = {
    1: 'CarPlay / CarLife',
    2: 'Connect phone via USB',
    3: 'No phone connected',
    4: 'Starting ...',
    5: 'Device connected',   # session running (back since 2026-12-04, user)
    6: 'Reconnect the phone',
    7: 'Unsupported device',
    8: 'Service not running',
    9: 'Connect only the phone',
    10: 'Picture mode',
    11: 'Split screen',
    12: 'Full width',
    13: 'Tip: 16:9 + split screen',
    14: 'Widescreen: a bit softer',
    15: 'To switch: unplug phone',
    16: 'Split screen (active)',
    17: 'Full width (active)',
    18: 'Picture mode saved',
    19: 'Restart service',
    20: 'Service restarting',
    21: 'Restart system',
    22: 'Reboot head unit now?',
    23: 'Restart now',
    24: 'Rebooting ...',
    25: 'Not yet: 30 s after boot',
    26: 'Restart already running',
    27: 'Open the page again',
    28: 'Gateway not reachable',
    29: 'Reset refused by the unit',
    30: 'No answer from gateway',
    31: 'Start at boot: on',
    32: 'Start at boot: off',
    33: 'Setting saved',
    34: 'Start at boot',
    35: 'Show widget at startup: on',
    36: 'Show widget at startup: off',
    37: 'Show widget at startup',
    38: 'Decoder: Software',
    39: 'Decoder: Hardware',
    40: 'Decoder',
    41: 'Widget size: Full width',
    42: 'Widget size: Small',
    43: 'Widget size: Trip only',
    44: 'Widget size: Car only',
    45: 'Widget size',
    46: 'Please restart the system',
    50: 'Settings',
    51: 'Advanced',
    52: 'Reset',
    53: 'Reset all values?',
    54: 'Yes',
    55: 'No',
    56: 'Reboot',
    57: 'CarPlay',
    58: 'CarLife',
    59: 'Listen to audio',
    60: 'Listen to CarPlay',
    61: 'Listen to CarLife',
    62: 'CarPlay Settings',
    63: 'CarLife Settings',
    64: 'NAV to CarPlay / CarLife',
    65: 'NAV to CarPlay',
    66: 'NAV to CarLife',
    67: 'Press OPTION for',
    68: 'CarPlay Settings.',
    69: 'CarLife Settings.',
    79: 'CarPlay / CarLife Settings.',
}
CHINESE = {
    1: 'CarPlay / CarLife',
    2: '请用 USB 连接手机',
    3: '未连接手机',
    4: '正在启动 ...',
    5: '设备已连接',   # session running (2026-12-06: Chinese build)
    6: '请重新插拔手机',
    7: '不支持该设备',
    8: '服务未运行',
    9: '只连接手机',
    10: '画面模式',
    11: '分屏',
    12: '全宽',
    13: '提示：16:9 + 分屏',
    14: '宽屏：略模糊',
    15: '切换：拔下手机',
    16: '分屏（当前）',
    17: '全宽（当前）',
    18: '画面模式已保存',
    19: '重启服务',
    20: '服务正在重启',
    21: '重启系统',
    22: '现在重启主机？',
    23: '立即重启',
    24: '正在重启 ...',
    25: '开机后 30 秒内不可用',
    26: '已在重启中',
    27: '请重新打开本页面',
    28: '网关不可达',
    29: '主机拒绝重启',
    30: '网关无响应',
    31: '开机自启：开',
    32: '开机自启：关',
    33: '设置已保存',
    34: '开机自启',
    35: '启动时显示小组件：开',
    36: '启动时显示小组件：关',
    37: '启动时显示小组件',
    38: '解码器：软件',
    39: '解码器：硬件',
    40: '解码器',
    41: '小组件大小：全宽',
    42: '小组件大小：小',
    43: '小组件大小：仅行程',
    44: '小组件大小：仅车辆',
    45: '小组件大小',
    46: '请重启系统',
    50: '设置',
    51: '高级',
    52: '重置',
    53: '重置所有设置？',
    54: '是',
    55: '否',
    56: '重启',
    57: 'CarPlay',
    58: 'CarLife',
    59: '收听音频',
    60: '收听 CarPlay',
    61: '收听 CarLife',
    62: 'CarPlay 设置',
    63: 'CarLife 设置',
    64: 'NAV 键进入 CarPlay / CarLife',
    65: 'NAV 键进入 CarPlay',
    66: 'NAV 键进入 CarLife',
    67: '按 OPTION 键进入',
    68: 'CarPlay 设置。',
    69: 'CarLife 设置。',
    79: 'CarPlay / CarLife 设置。',
}
# The checkbox texts of the settings pages (ids 100..116, models 1000..1016 in NbtAndroidAuto.xml). Until 2026-12-06 they
# were only the English text= attributes of the XML, so they stayed English in every language.
CHECKBOXES = {
    100: ('Automatisch verbinden', 'Connect automatically', '自动连接'),
    101: ('BACK halten: anzeigen', 'Hold BACK to show', '长按 BACK 显示'),
    102: ('Info-Overlay anzeigen', 'Show info overlay', '显示信息叠加层'),
    103: ('Vollbild-Anzeige *', 'Full screen display *', '全屏显示 *'),
    104: ('Software-Decoder *', 'Use software decoder *', '使用软件解码器 *'),
    105: ('Bildrate begrenzen *', 'Limit frame rate *', '限制帧率 *'),
    106: ('Bildrate anzeigen', 'Show frame rate', '显示帧率'),
    107: ('Lautstaerkeaenderung anzeigen', 'Display volume changes', '显示音量变化'),
    108: ('Grosses Info-Overlay', 'Use large info overlay', '使用大号信息叠加层'),
    109: ('Overlay-Position alternativ', 'Alternative overlay position', '叠加层换到备用位置'),
    110: ('Runde Ecken bevorzugen', 'Prefer rounded corners', '优先圆角'),
    111: ('Bluetooth beibehalten *', 'Maintain Bluetooth *', '保持蓝牙 *'),
    112: ('TEL zu CarPlay ohne BT', 'TEL to CarPlay when BT off', '蓝牙关闭时 TEL 键进 CarPlay'),
    113: ('Favoriten vor Anrufliste', 'Favourites before Recent calls', '收藏夹优先于最近通话'),
    114: ('BMW-Zeichen auf Favorit 8', 'BMW to favourite 8', '宝马图标改为收藏 8'),
    115: ('Audioquelle wiederherstellen', 'Restore audio source', '恢复音频源'),
    116: ('Interaktion debuggen', 'Debug interaction', '调试交互'),
}
# The author line at the bottom of the Settings page (text id 117, model 1017 in NbtAndroidAuto.xml). One name for all
# three, so a car set to any language reads the same.
AUTHOR = '作者：蓝衫'
for texts in (GERMAN, ENGLISH, CHINESE):
    texts[117] = AUTHOR
for texts, column in ((GERMAN, 0), (ENGLISH, 1), (CHINESE, 2)):
    for key, value in CHECKBOXES.items():
        texts[key] = value[column]
# The status lines once more for the full-screen page (state 13, iDrive's TerminalUI type; user 2026-12-04): there an
# element of iDrive's covers the line's start, so these copies start with HOLD_PAD spaces. Ids HOLD_FIRST.. in the
# order of HOLD_STATUS; the plugin maps them the same way (aa_entry_plugin.cpp, kHoldPadFirst).
HOLD_PAD = 30   # 20 until 2026-12-04 (car: "Device connected" lost its "Devi")
HOLD_FIRST = 70
HOLD_STATUS = (2, 3, 4, 5, 6, 7, 8, 9, 46)
for texts in (GERMAN, ENGLISH, CHINESE):
    for i, base in enumerate(HOLD_STATUS):
        texts[HOLD_FIRST + i] = ' ' * HOLD_PAD + texts[base].strip() if texts[base].strip() else texts[base]
    # the two lines under the status, where the settings are (user 2026-12-04; aa_entry_plugin.cpp kTxtHint*): "Press
    # OPTION for" (67), then "CarPlay Settings." / CarLife / both (68 / 69 / 79, by the phone); padded alike
    for i in (67, 68, 69, 79):
        texts[i] = ' ' * HOLD_PAD + texts[i]
# Which texts each language file carries. iDrive picks the file of its own language, so a car set to a language we
# have no file for (or one whose Chinese file name we do not know: the head unit's own text DBs decide it) shows
# whatever it falls back to. NBT_MENU_LANG=de|en|zh (or --lang <x> after the output directory) therefore puts that
# language into EVERY file: the build of a car that is to show one language whatever iDrive is set to.
# NBT_MENU_ENCODING: utf-8 (default, no BOM) or gb18030, should the head unit's text DB read Chinese differently
# (not verified on the car yet: 2026-12-06, the car was offline).
forced = ''
if '--lang' in sys.argv[2:]:
    forced = sys.argv[sys.argv.index('--lang', 2) + 1].strip().lower()
forced = os.environ.get('NBT_MENU_LANG', forced).strip().lower()
by_language = {'de': GERMAN, 'en': ENGLISH, 'zh': CHINESE}
if forced and forced not in by_language:
    raise SystemExit('unknown language: %s (de, en, zh)' % forced)
encoding = os.environ.get('NBT_MENU_ENCODING', 'utf-8').strip() or 'utf-8'
languages = ['de', 'en-UK', 'en-US', 'es-US', 'es-ES', 'fr-FR', 'fr-CA', 'it', 'pt', 'ru', 'zh-CN', 'zh']
with zipfile.ZipFile(output / 'NbtAndroidAuto_ALL_Texts.zip', 'w', zipfile.ZIP_DEFLATED) as archive:
    for language in languages:
        if forced:
            texts = by_language[forced]
        elif language == 'de':
            texts = GERMAN
        elif language.startswith('zh'):
            texts = CHINESE
        else:
            texts = ENGLISH
        body = '100000=' + language + '\n' + ''.join('%d=%s\n' % (k, v) for k, v in sorted(texts.items()))
        archive.writestr(language + '.txt', body.encode(encoding))
with zipfile.ZipFile(output / 'NbtAndroidAuto_ALL_Images.zip', 'w'):
    pass
print('Local package resources created:', output, '| texts:', forced or 'per language', '| encoding:', encoding)
