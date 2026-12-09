# C778 in-system firmware update over CSI

On the tested Raspberry Pi 5 setup, the C778 can be reprogrammed over the
I²C control wires in its existing CAM/DISP 0 CSI cable. The C778 remains
connected and powered during programming. The HDMI source is optional for
this operation. Close every application using the CSI capture path first.

The updater reads and verifies the LT6911UXE chip ID, compares all 32 KiB of
the firmware Flash area against the supplied image, saves the old area
before an erase, programs the new image, and verifies all 32 KiB by readback.
The build does not contain a firmware image. Obtain the correct Lontium HEX
for your board, wiring, and output profile.

## Raspberry Pi 5, CAM/DISP 0

Build and apply the [Pi 5 CSI0 driver and overlay](../README.md#4-load-temporarily)
first. If a blank chip does not bind, the same overlay can be applied with
`./scripts/load.sh --allow-unbound`, which leaves it available for the updater.

```sh
make firmware
./scripts/c778-hex-to-bin.py /path/to/LT6911UXE.hex ./target.bin
sudo ./scripts/c778-firmware.sh check ./target.bin
sudo ./scripts/c778-firmware.sh update ./target.bin ./original-flash.bin
```

`check` exits with 0 when the Flash and running version match, 2 when the
Flash differs, 3 when the Flash matches but the chip still runs another
version, or 1 on an operation error (5 if the chip fails to acknowledge).
`update` skips programming if the Flash already matches. A successful write
returns 3 or 4 to indicate that activation is pending. The backup path must
be new. Keep a verified original image and a recovery path before updating.
If full readback verification fails, keep the module powered and consult
the backup and log before resetting it.

After a verified write, **reset the C778 itself** through its RSTN signal or
cycle its 5 V supply. A Raspberry Pi reboot alone may leave C778 powered.
The host does not need a reboot for this workflow. After reset, run
`check` again and confirm exit 0 before starting video or audio capture.
The software temporarily unloads the CSI receiver before releasing the
bridge driver and restores the drivers in the reverse order.

The validated hardware is Pi 5 CSI0 at I²C bus 10, address `0x2b`, chip ID
`0x2102`. The tested production image is `26120801` (Flash CRC `0xB1`).
The production image was written, verified across 32 KiB, and booted by
cycling C778 power. The board then passed a 4K60 CSI0 preview and the 1 kHz /
1.5 kHz I²S stereo loopback. These results cover the tested CSI0 connection.

## Factory desktop image

Install the existing [factory desktop workflow](pi5-audio-factory.md) first.
Build the updater, then install the approved production HEX **privately**
into the image:

```sh
make firmware
sudo ./factory/install-firmware.sh pi /path/to/production.hex
```

At desktop startup the monitor shows the firmware check. If Flash is
blank or different, it shows **正在烧录 C778 固件，请勿断电**, saves the old
32 KiB under `/var/lib/c778-firmware/`, writes the image, and verifies it.
The audio/video test starts only after the verified image is running and
the capture drivers have been restored. An already-correct module starts
testing without an erase or reset.

If there is no wired reset control, the display waits for an operator to
power-cycle the C778 while the Pi stays running. An automated fixture can
provide a root-owned executable `/etc/c778-firmware/reset-module` to pulse
the board's wired RSTN or cycle its 5 V supply. Wire and validate that
fixture first. The service waits for the target runtime version after the
hook returns. The service log is
`sudo journalctl -u c778-factory-firmware.service -b`.

The firmware writer uses the published GPL-licensed Lontium Linux driver
v2.0 protocol with a checked userspace I²C transport and full-block
readback. The media driver remains independent of the writer.
