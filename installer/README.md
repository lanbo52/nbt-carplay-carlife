# NBT CarPlay / CarLife installer

Installs CarPlay and Baidu CarLife on an original BMW NBT (QNX). Afterwards **ConnectedDrive** has the entry
**CarPlay / CarLife**, in Chinese whatever language iDrive is set to. Android Auto is still in the package but switched
off: `boot.sh` sets `carlife.on` at every boot, so an Android phone runs CarLife. To bring Android Auto back, delete
that one `touch` line in `boot.sh`. The installer only needs SSH access to the NBT: IP address and root password. The
password is not stored anywhere. Its window is in German, English or Chinese, following the computer's language;
`--lang de|en|zh` (or the environment variable `NBT_INSTALLER_LANG`) overrides it.

## First: SSH access

The stock NBT does not accept SSH logins, so SSH has to be unlocked once:

- with **FeatureInstaller**. It can take several attempts, and the last step sometimes reports errors although SSH
  works: test the connection afterwards, e.g. `ssh root@169.254.199.99`;
- or yourself through the debug serial port: [../docs/SSH-ACCESS-SERIAL.md](../docs/SSH-ACCESS-SERIAL.md).

The root password is given in this forum thread (about the NBT Evo in the Toyota Supra):
[SSH access guide (supramkv.com)](https://www.supramkv.com/threads/ssh-access-guide-supra-nbtevo-headunit.24190/).

Unlocking SSH changes the head unit's configuration. Like everything here, you do it at your own risk.

## Use

1. Connect the laptop to the car with the ENET cable, ignition on. The NBT usually answers at `169.254.199.99`.
2. Start the installer:
   - Windows: `NBT-CarPlay-CarLife-Installer-<version>.exe` (the version is the payload's, e.g. `-1.0`) — run the
     newest one, the installer shows its version before it writes anything
   - macOS: `NBT-CarPlay-CarLife-Installer-<version>.app`; the first time open it with right-click → Open (the app is
     not signed).
3. Enter the IP address and the password, click **Install / Update**. The **Gateway** field (for **Restart system** on
   the iDrive page) can stay empty: the installer then looks up the car's gateway itself, or keeps the one already
   stored. **Search** fills the field from the car; an address typed in replaces the stored one. If nothing is found,
   the log says so and the page answers "Gateway not reachable": type the gateway's IP address (shown e.g. by ISTA or
   E-Sys) into the field and install again.
4. Restart iDrive.
5. Plug in the phone and open **ConnectedDrive → CarPlay / CarLife**.

**Update:** run the installer of the new release the same way; settings are kept. **Uninstall** removes exactly the
two installed folders. **Export vehicle logs to Desktop** writes a read-only diagnostic ZIP to the computer's Desktop,
e.g. for a bug report. It includes the current and previous service logs, CarLife/CarPlay session logs, USB/process/
system-log snapshots and installed settings; it never collects certificates or private keys. The ZIP can contain
vehicle, phone, Bluetooth or location identifiers, so inspect it before sharing publicly.

## What is written to the NBT

| Folder | Content |
|---|---|
| `/var/opt/hmi/data/rw/NbtAndroidAutoRT/` | The service and its programs, certificates, `boot.sh`, `restart.sh`, settings files, CarPlay pairing (`carplay/`), `logs/`, `snapshots/` |
| `/var/opt/hmi/data/rw/Plugins/NbtAndroidAuto/` | The iDrive plugin (menu entry and page) |

Every file is written as `.tmp` first, read back, compared byte by byte and only then renamed. No other system file
is changed. In memory only, gone at the next reboot: at every boot `boot.sh` links the CarPlay call library as the car's
hands-free engine's `/opt/speech/lib/liba2i_client.so` (process manager link, docs/CARPLAY.md; only with "Maintain
Bluetooth" ticked in iDrive's Advanced settings, unticked by default since 2026-12-03), and the service keeps
its state in `/fs/ram3` and `/dev/shmem`. After **Uninstall**, reboot the head unit: the hands-free engine keeps the
library loaded until then (it only passes the car's audio through while no CarPlay call runs).

## Without the app (Windows, macOS, Linux)

```
pip3 install "paramiko>=3.4,<4"
python3 nbt_aa_installer.py
python3 nbt_aa_installer.py --cli install
```

The first line installs paramiko (version 4 no longer supports the NBT's old `ssh-rsa`), the second opens the window,
the third installs from the terminal (`--gateway <ip>` sets the gateway address, otherwise it is searched);
`--cli reboot` reboots the head unit (`nbt_reset` through the gateway, as "Restart system"). The `payload/` folder must be next to the script.
**Restart NBT** sends the HSFZ reset packet directly to the gateway (port 6801) and needs no SSH login; the GUI uses
the Gateway field, then a LAN search, then the gateway stored on the head unit.

## For developers

- `python installer/make_payload.py [version]` collects the build's files into `installer/payload/`, with
  `manifest.json` (SHA-256 per file). The version is a release number (`1.0`, then `1.1`, `1.2`, ... for each release),
  not a date; the installer shows it and writes it to the car's `NbtAndroidAutoRT/VERSION`. The folder is not checked in.
- `installer/build_windows.ps1` builds the Windows .exe, `installer/build_mac.sh` the app on a Mac.
- The iDrive texts come from `src/idrive/make_aa_entry_resources.py` (run by the build). German for `de`, Chinese for
  `zh-CN` / `zh`, English for the other languages; `NBT_MENU_LANG=de|en|zh` puts one language into **every** language
  file (the shipped build uses `zh`, so the menus are Chinese whatever iDrive is set to), `NBT_MENU_ENCODING=gb18030`
  switches the text files from UTF-8 to GB18030. The checkbox texts of the settings pages are text ids 100..116
  (`CHECKBOXES`), used by the `textModel`s 1000..1016 of `NbtAndroidAuto.xml`.
- For tests in a QNX VM there are hidden options `--key <ssh-key>` and `--root <test folder>`, which install below a
  test folder instead of the system.
