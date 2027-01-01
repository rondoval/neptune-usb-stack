# Release notes - Neptune 6.6

Everything in this archive reports version **6.6**, followed by the CPU it was built for.

**Upgrading from 6.5:** run the installer and restart the Amiga. If your Kickstart ROM has
Neptune in it, build the ROM again with this release.

## Xbox One and Xbox Series controllers

* **Xbox One and Xbox Series controllers work on a USB cable** through `arosx.usbclass`, as Xbox
  360 controllers do: programs that read controllers through `arosx.library` get the same buttons,
  sticks and triggers. The Series controllers' Share button is not read, they do not rumble, and
  the Xbox Wireless Adapter is not supported. Not tested yet.

## SMSC LAN95xx network adapters

* **USB network adapters with an SMSC (now Microchip) LAN95xx chip work** through the new
  `smsc95xx.usbclass`, which hands them to the TCP/IP stack as `usbsmsc95xx.device`: the LAN9500
  and LAN9500A, LAN9505 and LAN9505A, LAN9512, LAN9514, LAN9530, LAN9730 and LAN89530. Not tested
  yet.

## Bug fixes

* **USB tethering (RNDIS, as Android phones offer it) no longer corrupts memory** when full-size
  packets are sent or received, and copes with devices that run one packet straight into the
  next. This was a fault in `rndis.usbclass`.
* **A USB MIDI device that is unplugged and plugged back in carries MIDI again** in the programs
  linked to it, without linking them again. Programs can also link to a MIDI device before it is
  plugged in. This concerns `camdusbmidi.usbclass`.
* **USB keyboards during boot and in the Early Startup menu,** and any keyboard set to
  `bootkeyboard.usbclass`: a released modifier key is reported as released, two keys pressed at the
  same moment both arrive, holding more keys than the keyboard can report no longer releases and
  repeats them, and a keyboard with large reports no longer corrupts memory.
* **Ctrl-Amiga-Amiga on a USB keyboard warns every program that asked to be warned before a
  reset,** as the Amiga's own keyboard does. Only the first of them was warned, so a file system
  such as PFS3 could lose the writes it still held. This concerns `hid.usbclass` and
  `bootkeyboard.usbclass`.
* **A USB HID device whose report map carries a reserved item as padding** is no longer refused.
  This concerns `hid.usbclass`.
* **A partition whose RDB entry has no usable geometry is skipped with a warning** instead of being
  mounted. The warning in the USB log names the unit and points to HDToolBox.
* **USB devices used through `usbraw.device`** (`rawwrap.usbclass`): reads that keep timing out no
  longer add a line each to the USB log, flushing or resetting a unit no longer crashes, clearing
  it no longer cuts the next read short, and reading from a high-speed device no longer loses data
  or overwrites memory. Changing a unit's buffer mode in its settings while the device is plugged
  in no longer crashes: the new mode applies when the device is plugged in again. With read-ahead,
  a program that reads more slowly than the device sends no longer loses data: the device waits
  while the buffer is full. A read waiting when the device stalls or goes away ends with an error,
  where it could end with no data and no error; a NAK timeout still ends it short. What the device
  had sent when a read was flushed, reset, or cut off by a timeout or a stall is no longer dropped.
  A program that aborts a read or a write just as the class handles it can no longer have it
  answered twice or break the class's queue of requests.
* **`USBSonixcam` shows every image the camera sends.** It lost at least every other one, because
  it saw the end of an image only once the next one had begun.
* **cAMIra and other VHI programs get a picture when the USB bus has no room for the size they ask
  for,** in the largest smaller size that fits, where they got an error. A size can need more than
  the camera's connection carries, or more than is left beside other devices streaming on the same
  USB controller. This concerns `neptune.vhi`.
* **Ctrl-C ends a VHI program's wait for a camera picture at once,** and the program sees it
  straight away. A picture that did not come held the program for up to 5 seconds. This concerns
  `neptune.vhi`.
* **A USB device goes to the class made for it when a more general class would also take it.** A
  device that offers both RNDIS and CDC Ethernet, as Linux USB gadgets do, is driven by
  `cdceth.usbclass`; an ASIX network adapter by `asixeth.usbclass` when `rawwrap.usbclass` is set
  to bind vendor-specific interfaces; an eGalax touch screen by `egalaxtouch.usbclass` where
  `bootmouse.usbclass` took it.
* **USB network adapters with a Microchip LAN7800 or LAN7801 chip** (`lan78xx.usbclass`): a
  program that opens one just after it is plugged in gets its real address, not an empty one;
  requests sent to an adapter that has been unplugged are answered where they hung; an address
  the TCP/IP stack sets is the one the adapter receives on; programs that ask are told when the
  cable is plugged in or pulled, and get the speed the link runs at; the adapter asks the network
  switch to pause, where it lost packets in fast downloads. The network port built into a
  Raspberry Pi 3B+ uses the board's own address under Emu68, where it got a made-up one. Not yet
  tested with Neptune: we have no such adapter.
* **A USB device that halts one of its endpoints on every transfer adds one line to the USB log,**
  "Endpoint ... was halted; cleared it.", where it added one per transfer without end: a USB disk
  adapter read through `usbraw.device` with no command sent added one every 20 ms. The line comes
  again once a transfer to that endpoint has worked.
* **A USB port that over-current switched off gets its power back once the over-current ends.**
  It stayed off until a reboot, or until its hub was plugged in again. A device that trips it again
  within 10 seconds of getting power, such as a USB disk that draws more than a Raspberry Pi 5
  gives its ports, waits longer each time before the power comes back: 1 second, then 2, 4 and so
  on, up to a minute. The USB log says "Over-current at port ..." at the first trip and "... trips
  over-current each time it gets power" when the wait reaches a minute, where it added a line at
  every change the hub reported: about 400 a minute on a Raspberry Pi 5 whose USB power limit had
  tripped. This concerns `hub.usbclass` and `hubss.usbclass`.
* **A window tells when a hub reports an over-current.** It lists the ports that were switched off, each
  with its hub and the device on it, and comes up together with the two log lines above. Which device
  drew too much it cannot say: ports often share one power limit, as on a Raspberry Pi 5, where one
  USB disk switches off all of them. Only the log told before. The window stays until you close it,
  whatever the close delay in the settings, as the mouse may have lost its power too. It appears
  under the same settings as the warning about a dead device, and not for a device whose popups are
  switched off.
* **A hub that is slow to say what changed at one of its ports no longer loses the device on it.**
  A USB 2.0 hub dropped the device as unplugged, and it could stay gone until it was plugged in
  again; a USB 3 hub set it up again from scratch, so a drive on it went away and came back. Both
  logged an over-current that had not happened. A read of the port that failed in another way
  cleared what had changed unseen, which could miss a device being plugged in. Now the port is
  read again the next time the hub reports it, and the USB log says once that its status could
  not be read, and once when it can be again. This concerns `hub.usbclass` and `hubss.usbclass`.
* **A USB 3 port whose link keeps failing is reset 5 times, then left alone** until a link works there
  again, and the USB log suggests checking the cable or the device. `hubss.usbclass` went on resetting
  it about once a second for ever, which filled the log and made USB sound on the same controller
  drop out.
* **The power needs of USB 3 devices are counted in full.** A device running at USB 3 speed states them
  in steps of 8 mA, and Neptune read steps of 2 mA: a disk that asks for 896 mA was shown and counted
  as 224 mA. A USB 3 port now counts as giving such a device 900 mA, or 150 mA on a hub without a
  power supply of its own, where the USB 2 limits of 500 and 100 mA were used. The low power warning
  therefore appears for USB 3 devices that ask for more than their port gives.
* **`USBEject` logs the drives it offers only when their number changes,** where it added a line
  each time any USB device came, went or was bound to a class.
* **A USB Attached SCSI (UAS) drive that is unplugged or loses power while it reads or writes no
  longer hangs the hub it was on.** That hub saw no device plugged into any of its ports again
  until a reboot. This concerns `massstorage.usbclass`.
* **A UAS drive is back sooner after a transfer that failed on a bad connection.** Neptune resets
  the drive at once. It first asked the drive to drop the command, and an ASMedia ASM1153E that had
  lost packets then answered nothing for up to three quarters of a minute. This concerns
  `massstorage.usbclass`.
* **A USB device switched to another of its configurations no longer keeps the endpoints of the
  one before** (with `xhci.device` 6.9). Neptune switches a device to its next configuration when
  no class takes the first. The controller kept the old configuration's endpoints, and the USB
  bandwidth set aside for them, which other devices on the same controller then could not use.
* **A USB 3 device that starts streaming no longer keeps power-saving settings that do not suit
  the stream.** Neptune set up a USB 3 device's link power saving once, when the device was
  configured. When a program then switched the device to a setting that streams audio or video,
  its link could still enter power-saving states that take longer to leave than the stream allows
  between packets, which USB 3 does not permit.
* **A class that sets a device's configuration again can switch the device's settings as
  before.** Setting a configuration puts a USB device's interfaces back at their first settings,
  but Neptune went on listing the settings from before. A request for one of those was answered
  as done without reaching the device, which stayed at its first setting.

## For class authors

* **`psdAbortPipe()` may be called from any task,** not just the one that owns the pipe's reply
  port, for example from `usbDoMethodA()` on the caller's task. On a legacy (V1/V2) controller
  driver such a call needs one free signal while it runs; without one, the error is logged and the
  pipe is not aborted.
* **`psdFreeRTIsoHandler()` stops a stream that is still running** before it frees the handler.
  The controller driver refuses to remove the handler of a running stream, so it went on calling
  the hooks of a handler that was freed. Calling `psdStopRTIso()` first, as every class in Neptune
  does, is still the way to stop a stream.
* **`psdSetDeviceConfig()` puts every interface of the configuration at its alternate setting 0,**
  as the device does, also when the configuration is the current one. When the device or the
  controller refuses the configuration, the device keeps its configuration and its interfaces
  their alternate settings. Transfers in flight may still be aborted. When `xhci.device` 6.x cannot
  restore the old endpoints after a refusal by the device, the device is left unconfigured.
  `psdSetAltInterface()` no longer switches an interface that is not in the current configuration.
  `psdSetDeviceConfig(pp, 0)` unconfigures the device on `xhci.device` 6.x, where it failed.
* **`UCCA_Priority` ranks a class across the whole device.** The class scan offers a device to the
  classes one priority at a time: every unbound interface, in every configuration, then the device
  as a whole. A class that binds the device is asked before a class of lower priority that binds
  interfaces, and the device is switched to another configuration for a class of higher priority.
  Forced bindings still come first.

# Release notes - Neptune 6.5

Everything in this archive reports version **6.5**, followed by the CPU it was built for.

**Upgrading from 6.4:** run the installer and restart the Amiga. If your Kickstart ROM has
Neptune in it, build the ROM again with this release.

## Bug fixes

* **USB sound adapters play again after they have been asleep.** With power saving on, an adapter
  plugged in directly, not through a hub, could stop answering once it had slept, and programs
  got no sound from it.
* **Unplugging a USB sound adapter while a program plays through it** no longer stops every other
  USB device. The same goes for unplugging the hub it is on. This was a fault in
  `usbaudio.usbclass`; the adapter works again once the program has stopped playing and the
  adapter is plugged back in.
* **USB could hang when a sleeping device was used, released or unplugged** just as Neptune was
  putting it to sleep or waking it. Neptune and its classes no longer wait for each other there.
* **A device that is unplugged and plugged back in quickly works again.** The same goes for one that
  is replugged while Neptune is still busy with another device on the same hub. Neptune could miss
  that it had been unplugged, and the device then stayed dead until it was unplugged once more.
* **Keyboards, mice and game pads (`hid.usbclass`):**
  * An idle mouse or keyboard no longer stops working after other devices on its hub have been
    unplugged a few times. Neptune added up the transfer errors that each unplug can cause, however
    far apart they were, and gave the device up. Bluetooth controllers (`bthci.usbclass`) and the
    camera button (`usbvideo.usbclass`) were counted the same way.
  * If you delete all actions of a key or button in the action editor, they stay deleted. They used
    to come back with the next start.
  * Unplugging a device, or changing its actions, while a sound, key string or shell command that it
    had started was still waiting to run could crash the Amiga.
  * A device that kept failing could crash the Amiga when it was put to sleep or woken, or when a
    game used its rumble motors.
  * Unplugging a keyboard or mouse while a key or button is down no longer leaves it pressed. The
    key used to go on repeating.
  * The *HID Control* window can be opened again after the settings have been reloaded.
  * The *mod* and *not* operations on variables work: *mod* only copied the value, *not* did
    nothing.
* **Network adapters no longer stop after 21 receive errors.** Neptune counted all errors since the
  adapter was plugged in, even with good packets in between. This concerns `asixeth`, `cdceth`,
  `ethwrap`, `moschipeth` and `rndis.usbclass`.

## For class authors

The library's functions and headers have not changed, so a class that uses only those needs no
rebuild. Check how it waits for its own task, though:

* **Wait with `psdBorrowLocksWait()`, not `Wait()`,** when Neptune calls your class to bind,
  release, suspend or resume. Neptune holds the device's lock during these calls. If your task needs
  it, for example in `psdSetAltInterface()`, a plain `Wait()` hangs USB. This was so in 6.4 too, and
  `psdBorrowLocksWait()` works the same there.
* **Two more places need the lock now:** `psdSetDeviceConfig()` takes it when the device is on
  `xhci.device`, and it is held during `UCM_AttemptResumeDevice`.
* **Lock a device before the base,** never while you hold `psdLockReadPBase()`.
* **A sleeping device is woken before your class has to release it,** so your task can still talk to
  it then.

`neptune.doc` now describes `psdBorrowLocksWait()`, with an example, and `neptune_class.doc` says
where to use it. Both are in the `docs` folder of the source repository.

# Release notes - Neptune 6.4

Everything in this archive reports version **6.4**, followed by the CPU it was built for.

**Upgrading from 6.3:** run the installer, then open Neptune USB once and save. It loads this
release's new classes, `usbaudio2.usbclass` and `bthci.usbclass`, by itself, and saving makes
them load at every start.

## USB Audio devices: a new class

* **New class, `usbaudio2.usbclass`:** audio interfaces, DACs and headsets built to USB Audio
  2.0 appear as AHI modes named after the device, such as "UMC204HD 192k: HiFi stereo". They
  play, record, or both at once, at the rates the device offers (tested up to 192 kHz), in 16
  or 24 bits.
* **USB Audio 1.0 devices can use the new class too. Please try yours:** a later release will
  remove `usbaudio.usbclass`, and a device that fails on the new class can only be fixed if it is
  reported (see *To report a device* below). For now `usbaudio.usbclass` still takes these
  devices unless you choose otherwise. To move one: in Neptune USB open the device's window,
  right-click its *Audio Control* interface and pick `usbaudio2.usbclass`, then unplug the device
  and plug it in again; save to keep the choice. AHI then lists the device under new mode names,
  so a unit in the AHI preferences that used it has to be set again. *None* in the same menu
  gives the device back to the old class.
* **AHI's controls reach the device:** output volume, input gain, monitor volume, and the choice
  of input and output.
* **Settings per device** (Settings in Neptune USB):
  * Device: what the class made of the device: its channels, rates, clock, AHI modes and fixes.
  * Playback: latency, the highest rate and the clock source.
  * Controls: the device's other controls, such as trims, mutes and phantom power.
  * Equalizer, for a device that has one: a slider per band.
  * Status: the jacks, the device's clock, the streams and their counters.
  * Fixes: the device's built-in fixes, on or off.
* **Unplugging a device while a program plays** doesn't hang the program: it plays on into
  silence until it stops, and a recording gets silence. Plugged back in, the device's modes return.
* **To report a device,** working or not: open its Settings, press *Save report* on the Device
  page, and send the file it saves.
* **Needs** a host controller driver with real-time isochronous transfers, such as
  `xhci.device` 6.5 or later from the Emu68 driver stack.
* **Plug the UMC204HD into a powered hub.** On a port without its own power supply it can
  start up silent, and stays so until it is plugged in again.
* **Devices that do not follow the standard** are listed in the README, each with the reason.
* **Tested on two devices:** a Behringer UMC204HD (USB Audio 2.0) and a C-Media USB sound
  dongle (USB Audio 1.0, IDs 08bb:2902). Never run on a device:
  * synchronous devices;
  * USB Audio 1.0 devices that have a feedback endpoint, or that report their own volume keys
    and jacks to the computer;
  * 5.1 and 7.1;
  * record-only devices such as USB microphones;
  * graphic equalizers and delay controls;
  * the fixes for MOTU interfaces and for some TEAC devices and headsets.

## Wireless adapters for Harald

* **New class, `bthci.usbclass`:** a USB Bluetooth dongle becomes a unit of `bthci.device`,
  the transport that the Harald stack uses. The class only carries packets between the dongle
  and the stack; pairing, keyboards, mice and sound are Harald's, which is installed
  separately.
* **`bluetooth.usbclass` is gone.** It claimed the same dongles and had no stack behind it;
  the installer removes it.
* **Forcing a class on a device in Neptune USB works for a class that takes one of the device's
  interfaces,** as `bthci.usbclass` does: the device's interfaces are offered to that class. The
  forced binding used to fail, and no other class was asked either.

## Emu68 SD cards in a USB card reader

* An Emu68 SD card keeps its Amiga partitions inside *virtual drives*: partitions (MBR type
  `0x76`, or Emu68's GPT type) that each hold a whole RDB disk. In a USB card reader, those
  partitions now mount as they do under Emu68, with their own names. Each virtual drive is a
  unit of `usbscsivd.device` (the reader's `usbscsi.device` unit × 10, plus 0-9), so HDToolBox
  can partition it too: set its tooltype `SCSI_DEVICE_NAME=usbscsivd.device`.
* Through the reader's own `usbscsi.device` unit, the virtual drives' blocks are read-only, so
  nothing writes them by two routes.
* Swapping the card and Eject cover the virtual drives' volumes too.

## Ejecting and unplugging drives

* **An eject is refused while a file or drawer on the drive is open,** Directory Opus windows
  included, and the requester names the volume. On PFS3 volumes it used to go ahead, and the
  program holding the file could then hang when it closed it.
* **No "BUSY" disk icons are left behind** after an eject on desktops such as Directory Opus 5.
* **Neptune USB's Eject button works on a sleeping drive.** With power saving on, a drive left
  alone for half a minute sleeps, and the button was greyed out until something woke it.
* **A drive pulled out while a file or drawer on it is open** no longer leaves the program to hang
  when it closes the file. The volume stays listed, and comes back with its open files when the same
  drive is plugged back in.

## H.265 cameras

* **Support for H.265 cameras, untested:** no H.265 camera was at hand. USB video has no H.265
  format of its own, so such cameras name it in their own way, `H265` or `HEVC`; both are
  listed as `H265`. `USBVideo` is built to record them into `.mkv` files
  (`USBVideo FORMAT=H265 TO=RAM:cam`) and to show the live picture, which needs
  `videocodec.library` 0.5 and `rpivid.codec` from the Emu68 driver stack.
* **Key frames on request from more cameras.** After lost frames `USBVideo` asks the camera for
  a key frame, so the picture heals sooner. Besides the request of the USB-IF *H.264 Payload
  1.00* extension unit, which it used before, it now has the standard requests of UVC 1.1 and
  1.5. Those are untested: no camera at hand offers them.
* **For programmers:** `usbvideo.device` has a new command, `NSCMD_UV_KEYFRAME`, that asks the
  camera for a key frame, and `<devices/usbvideodevice.h>` names `UVFCC_H265`.

## USB drive geometry

* **A USB drive's cylinders cover all of it,** on 4 KiB boundaries: a 64 GB stick is 59,153
  cylinders × 32 heads × 64 sectors, to the last block. The old geometry could leave megabytes
  beyond the last cylinder. `nvme.device` and the virtual drives use the same rule.
* **Drives already partitioned are not affected:** an RDB keeps the geometry it was partitioned
  with, and HDToolBox opens it as before; FAT, NTFS and other PC partitions (MBR or GPT) are
  found by block number, never by geometry.
* **A drive's own geometry is used only if it matches the drive's size exactly;** a made-up one
  no longer switches on Simple SCSI.
* **Fix Capacity** (for drives that report one block more than they have) is switched on only
  when the drive cannot read its last block, no longer because its block count is odd.

## ASIX network adapters

* **Adapters with the ASIX AX88772A, AX88772B or AX88772C chip work,** among them the D-Link
  DUB-E100 revisions C1 and D1 (IDs `2001:1a02`, `0b95:772a` and `0b95:772b`). Tested with a
  DUB-E100 rev D1 (AX88772C) and Roadshow; no AX88772A was at hand. Contributed by GT76a.

## Bug fixes

* **USB devices no longer go to sleep when the clock is set during startup.** With power saving
  on, every idle device fell asleep the moment the clock was set (by `SetClock` or a network time
  sync), instead of after the idle time set in Neptune USB.
* **A device no class has taken is no longer put to sleep** when power saving is on. Some, such
  as the Realtek RTL8761B Bluetooth dongle, then stopped answering until they were unplugged, so
  a class loaded later could not take them.
* **A sleeping USB device woken by its own class could leave that class hung,** with every request
  to the device unanswered until a reboot. Any class without power saving of its own could do
  this. Such a class is now released, and the device offered to the classes again, a moment later.
* **A command a USB drive refuses comes back at once, with the drive's reason,** not after 20 to
  30 seconds with none: a stall was cleared twice, and some drives then drop their answer.
* **With Simple SCSI on, the commands it filters out** are refused the way a drive refuses a
  command it does not know, instead of with an error that tools took for a missing unit.
* **A USB drive that stops answering is reset through its USB port,** as a reboot would, and the
  command is tried again. Some drives, mostly when short of power, stop answering in the middle
  of a copy. Before, every later request to such a drive waited a minute or more for nothing,
  until the drive was unplugged. A drive that keeps hanging is now given up on after three
  resets: its requests fail at once, and the log asks you to unplug it and plug it in again.
* **Unplugging a mouse, keyboard or other device no longer logs errors,** a mouse without an
  idle setting no longer logs a warning when it is plugged in, and Logitech mice and keyboards
  no longer log two warnings about a Bluetooth setup they don't use. Plugging in the UMC204HD or
  another USB Audio 2.0 device no longer logs warnings either, and neither does a port that is
  reset before its device is set up. These lines are kept as information.
* **A drive that reports its own power supply no longer logs a low power warning when it
  sleeps.** Some USB SSD enclosures report one. Such a device asks the port for no power, so
  the little a sleeping device is counted as drawing looked like too much.

* **USB 3 hubs plugged straight into a Compute Module 4's USB port work.** With USB link power
  management on, some (Genesys `05E3:0610`) stopped answering as soon as they were set up, then
  dropped off and came back over and over, and nothing behind them worked. Hubs no longer get the
  USB 2 light-sleep state.
* **Some USB 2.0 hubs** (WCH `1A86:809D`, found in combo adapters) work: they answer the check
  after the switch to their faster multi-TT mode with no data, which Neptune took for a
  failure. A hub whose switch really fails now keeps working in its single-TT mode.
* **A USB drive that came back while its volume was still mounted** (unmount on removal off, or
  a hub power cycle) got a second volume, `UMSD1:` beside `UMSD0:`, one more each time; it now
  takes the existing one back. The fix for hub power cycles was contributed by pcotter72.
* **A program that cancels a USB disk request** (`AbortIO()`) gets it back at once if the drive
  has not started it, instead of after the drive has done it.
* **USB CD/DVD drives on machines with the CD filesystem only in the Kickstart:** a disc
  inserted after boot got a CD drive that could not start.
* **A disc or drive whose filesystem is missing** now says so in the log, naming the file
  (such as `L:ODFileSystem`), instead of mounting nothing without a word.
* **Filesystems stored in a USB drive's RDB load in cases that failed before:** files with
  debug information left in, some relocation formats, and drives with 1024- or 2048-byte
  blocks. Such a partition used to get the filesystem from ROM instead, or none.
* **A damaged RDB is no longer used:** its own checksum is checked now, like its other blocks'.
* **USB network adapters** (asixeth, cdceth, davicometh, ethwrap, lan78xx, moschipeth,
  pegasuseth, rndis) answer a TCP/IP stack's device query whatever the size of its query
  block: stacks built with the older SANA-II headers ask with a smaller one, which could be
  refused. Stacks asking with the current size now also learn the largest raw packet.
* **ASIX network adapters** (asixeth) no longer drop the packets that follow an odd-length one
  in the same USB transfer; they were counted as bad data. Contributed by GT76a.
* **Unplugging a USB MIDI device could stop all of USB** until a reboot, Neptune USB included:
  when its last transfer had failed, `camdusbmidi.usbclass` kept resending it to the gone device
  and never let go of it.
* **The firmware window of a USB device** (`dfu.usbclass`, opened by Settings in Neptune USB)
  no longer sends a request meant for devices in firmware-update mode to a device that did not
  answer its status request, and no longer offers Download and Upgrade for a device that is not
  in that mode. The window now says the device did not answer.
* **The USB-in-ROM script refuses modules Emu68 already carries**, such as `gic400.library`:
  Emu68 starts its own copy, and a second one in the Kickstart only got in the way.
* **Settings saved while USB ran from the Kickstart now work when it runs from disk:** the hub,
  mass storage and boot keyboard and mouse classes listed there weren't loaded, so no USB device
  came up. A class that can't be loaded is now named in the log. Contributed by pcotter72.
* **Neptune USB's Save button lights up when classes are added or removed** (Dir Scan, Add,
  Remove, or `USBAddClasses` from a shell while it is open). It stayed off, as if there were
  nothing to save.
* **`NeptuneUSB NOGUI SAVE` no longer adds the whole class list to the saved settings again**
  each time it runs.
* **The 040 and 060 archives run on a 68LC040 or 68LC060** (no FPU): their programs (the CLI
  tools, Neptune USB, USBEject) exited at once with return code 20. Contributed by erique.
* **Installing over a running Neptune no longer stops halfway** with "Couldn't copy a file ...
  object in use". Once the stack has played its plug-in or unplug sound, it keeps that sound
  file open, and the installer gave up when it couldn't replace it. It now keeps the installed
  sound and carries on.

# Release notes - Neptune 6.3

Everything in this archive - `neptune.library`, all 30 class drivers, Neptune USB, USBEject
and the command-line tools - reports version **6.3**, followed by the CPU it was built
for.

**Upgrading from 6.2:** run the installer; it replaces the old installation and your
settings are imported (see below).

## Poseidon for AmigaOS is now Neptune

At the request of the AROS Development Team, this project no longer presents itself
 as Poseidon. From 6.3 it is **Neptune - an incompatible fork of the Poseidon USB stack**.

**Neptune is not compatible with Poseidon:**

* Poseidon's classes and tools (the 4.x and AROS 5.x lines) do not run on Neptune, and
  Neptune's do not run on Poseidon.
* Host-controller drivers written for **Poseidon's V3 host-controller interface** are not
  supported. Neptune speaks the classic V1/V2 interface and its own context interface; the
  context interface is not part of Poseidon's API.

**What changed names:**

| | 6.0-6.2 | 6.3 |
|---|---|---|
| Library | `LIBS:poseidon.library` | `LIBS:neptune.library` |
| Class drivers | `SYS:Classes/USB/<name>.class` | `DEVS:USBClasses/<name>.usbclass` |
| Control panel | `SYS:Prefs/Trident` | `SYS:Prefs/NeptuneUSB` ("Neptune USB") |
| Commands | `PsdStackLoader`, `PsdDevLister`, `PsdErrorlog` | `USBStart`, `USBList`, `USBErrorlog` |
| | `AddUSBHardware`, `AddUSBClasses` | `USBAddHardware`, `USBAddClasses` |
| Optional tools | `DRadioTool`, `PencamTool`, `PowManTool`, `RocketTool`, `SonixcamTool`, `UPSTool` | `USBRadio`, `USBPencam`, `USBPowMan`, `USBRocket`, `USBSonixcam`, `USBUPS` |
| Settings | `ENV(ARC):Sys/poseidon.prefs` | `ENV(ARC):Sys/neptune.prefs` |
| Sounds | `SYS:Prefs/Presets/Poseidon/` | `SYS:Prefs/Presets/Neptune/` |
| Device popups | "Poseidon Popups" (PoPo) | "USB device notifications" |
| Settings-file datatype | `PSD` | `Neptune` |
| Archive | `Poseidon-<ver>-<cpu>.lha` | `Neptune-<ver>-<cpu>.lha` |

Every Neptune command now starts with `USB`, and every class driver ends in `.usbclass`, so
installing Neptune no longer replaces a Poseidon 4.x command, tool or class, and neither stack
can pick up the other's classes.

**One USB stack at a time:** Neptune does not start its USB controllers while Poseidon is
loaded. `USBStart` and `USBAddHardware` say why and stop, and so does Neptune USB in its log;
reboot without Poseidon. A Neptune class whose device
(`usbscsi.device`, `usbparallel.device`, ...) another USB stack already provides does not
start, and the log says so.

**What the installer does:**

* It disables the `Poseidon USB Stack` block in `S:User-Startup`, so the old stack is not
  started next to Neptune, and adds a `Neptune USB Stack` block if you ask for autostart.
  With a Poseidon 4.x installed the block is left alone: its installer uses it too.
* It offers to remove the 6.0-6.2 files listed above. Only files that report version 6 or
  newer are removed, so a classic Poseidon is never touched, and `poseidon.prefs` is kept.
* It removes the 6.0-6.2 copies of `AddUSBHardware`, `AddUSBClasses` and the optional tools,
  again only those that report version 6 or newer. If an earlier installation overwrote a
  Poseidon 4.x's `AddUSBHardware` or `AddUSBClasses`, copy them back from the 4.x archive.
* It copies sounds you added to `SYS:Prefs/Presets/Poseidon/` into the new drawer.

**Your settings:** on first start, if there is no `neptune.prefs`, Neptune imports
`poseidon.prefs`, moves the class and sound paths to the new drawers and class names, and saves
the result as `neptune.prefs`. Loading an old settings file by hand converts it the same way.
A classic Poseidon's (4.x) `poseidon.prefs` is not imported: Neptune starts with its defaults.
Neptune saves its settings in a format of its own, which Poseidon does not read.
Neptune USB's saved window positions start afresh, because the program's name changed.

**Programmers:** the library is opened as `NEPTUNENAME` (`"neptune.library"`), version
`NEPTUNE_LIB_MIN_VERSION`, with `<libraries/neptune.h>` and `<proto/neptune.h>`; the base is
`NeptuneBase`. The `psd*()` function names, structures and tags are unchanged; the settings
file's outer form is `IFFFORM_NEPCFG` (`NEPC`, was `IFFFORM_PSDCFG`).
The class protocol header is now `<libraries/neptune_class.h>`, with
`<proto/neptune_class.h>` (was `usbclass.h`, the name PoseidonDev uses); the base
`UsbClsBase`, the `usb*()` functions, tags and methods are unchanged. A class is built as
`<name>.usbclass`; file, romtag and library name must agree.
Classes built for 6.0-6.2 open `poseidon.library` and must be rebuilt.

The notes for 6.0-6.2 below keep the names those releases used.

## USB cameras

The new `usbvideo.usbclass` drives webcams that follow the USB Video Class standard (UVC 1.0,
1.1 and 1.5). It needs `xhci.device` 6.4 from the Emu68 driver stack on a Pi 4 or CM4.
Tested with a Logitech C930e, up to 1920x1080 at 30 frames a second.

* **Formats:** Motion-JPEG and uncompressed (YUY2, NV12 and others) in every size and rate
  the camera offers, and H.264 from cameras that carry it inside Motion-JPEG, such as the
  C930e. Other H.264 and VP8 cameras and bulk-transfer cameras should work but are untested.
* **cAMIra and other VHI programs:** the Installer offers to put `neptune.vhi` into
  `LIBS:VHI/`. Each camera is one input.
* **Camera settings** in Neptune USB: brightness, exposure, focus, white balance and the other
  standard controls, applied at once and saved per camera.
* **`USBVideo`** (optional tools) lists a camera's modes and records video into `.mkv` files,
  which play and seek on a PC and survive a crash up to the last frame written: H.264 and MJPEG,
  and uncompressed YUY2 and NV12 for a PC to work on. A file goes up to 4 GiB, then the recording
  goes on in the next. Each recording gets the next free number, so none is written over: `USBVideo
  FORMAT=H264 FRAMES=300 TO=RAM:cam` makes `RAM:cam-0001.mkv`, and without `FRAMES` it records
  until Ctrl-C. From its icon, or with `USBVideo GUI`, it opens a window (needs MUI) to pick a
  camera and a mode, record, and open the camera's settings.
* **A live picture from the camera:** with `videocodec.library` installed (PiStorm on a
  Raspberry Pi 4 or CM4) and a Picasso96 Workbench, starting an MJPEG, H.264, YUY2 or NV12 mode
  opens a second window with the picture, made by the VideoCore (YUY2 and NV12 look a little flat:
  the VideoCore reads their colours as full range). Drag its corner to any size.
  `USBVideo PREVIEW` does the same from the Shell, without MUI. If the picture never comes, the
  VideoCore is short of memory: raise `gpu_mem` in `config.txt`.
* **The camera's microphone** shows up as an AHI recording mode, and an idle camera is
  suspended when power saving is on.

Not yet supported: choosing the frame rate from a VHI program, still images, and
maker-specific controls.

Programmers: see `<devices/usbvideodevice.h>`.

## USB audio

* **Record-only devices** such as webcam microphones now get their own AHI modes, named
  "Rec".
* **Devices with several outputs** (loudspeaker and headphones, say): AHI's output choice
  now works - "All outputs", or a single output by name if the device can mute each one.
* **Volume and gain sliders** now follow the device's range evenly instead of losing most of
  the level in the first steps, and the volume no longer lands on the wrong control.
* **Fixed:** 24 bit mono recording, 8 bit recordings that were far too quiet, timing on high
  speed devices, and the sample rate set on the device.

Only the USB Audio 1.0 standard is supported.

## USB MIDI

* **Plugging in a MIDI interface no longer crashes the machine.**
* **Sending and receiving MIDI now work**, including System Exclusive of any length.
* **One CAMD device per interface**, with as many ports as the interface really has, so the
  MIDI Ports editor shows the right number. Two identical interfaces each get their own name,
  and every port can be used at once.
* **USB MIDI 2.0 devices** are used in their MIDI 1.0 mode.
* The settings window is gone - it had nothing to set. Name ports in the MIDI Ports editor.

**Upgrading:** the new CAMD driver is written to `DEVS:Midi/` the first time you plug the
interface in. Quit your CAMD programs and reboot, then, with camd.library 37, add the
interface once in the MIDI Ports editor.

## USB in ROM

* The custom Kickstart holds 1.5 MB of modules instead of 1 MB.
* The build script is now `python3 ROM/build-kickstart.py`, with the same arguments.

## Bug fixes

* **FAT sticks and drives** read and write several times faster. Copying a 64 MB file from a
  USB 3 stick to `RAM:` went from 2.8 to 18.7 MB/s, and a drawer of 594 small files copies to
  the stick in 12 s instead of 47 s. Mass storage no longer mounts volumes with settings that
  kept fat95 off its fast path (GH #24).
* Rare crashes and freezes under heavy load.
* **Behringer UMC204HD** now works, and its MIDI port appears once instead of twice.
* **NTFS and exFAT:** The filesystem stack size is now a setting in the mass storage settings.
* A busy device is no longer logged as a failed suspend.
* A device used at the very moment power saving put it to sleep could stop responding.
* No more "Adding RT Iso Handler failed" and silent audio after a device refused a setting
  change.
* A hub could stop seeing new devices after one was unplugged, until a reboot.
* Possible crash when a class driver was unloaded while still in use.
* Better recovery from errors on UAS disks.
* **USB floppy drives and other CBI devices** no longer stop responding after a failed
  command.
* Possible crash on disk change with several partitions.
* **USB drives** come back after Restart in Neptune USB, and when every drive has gone away and
  one returns within seconds (a quick replug, a hub power cycle); their volumes used to stay
  missing.
* Automatic restart of a USB device that stopped responding now also works with notifications
  switched off, before Workbench and from ROM.
* USB audio and video devices could be kept from power saving after a program quit without
  stopping its stream.
* **Full-speed host controllers** (such as the Subway clockport card) work again; since 6.1
  their root hub failed to enumerate.
* **USB audio:** webcam microphones now offer input gain; a second program can no longer
  open a device already in use; unplugging no longer leaks memory.
* **Standard USB network devices** (cdceth, CDC ECM/NCM) now pass traffic, including
  multicast; NCM no longer drops packets under load. The cdceth fixes were contributed by
  Maxime Vincent.
* **USB network adapters** (asixeth, davicometh, ethwrap, lan78xx, moschipeth, pegasuseth,
  rndis): fixed packet corruption or crashes, refused station addresses, and a send that
  could hang the program.
* **USB keyboards on `input.device` 50.x** (some custom Kickstarts): a key pressed once no
  longer repeats for ever. Contributed by pcotter72.
* **Flushing memory** (`Avail FLUSH`) with no USB device in use no longer hangs or resets the
  machine. Contributed by pcotter72.

# Release notes - Neptune 6.2 (released as Poseidon for AmigaOS 6.2)

Everything in this archive - `poseidon.library`, all 29 class drivers, Trident, USBEject
and the command-line tools - reports version **6.2**, followed by the CPU it was built
for.

**Upgrading from 6.1:** install the whole archive. Your settings are untouched. Every
binary in this release was rebuilt, so replace all of them rather than picking out
`poseidon.library`.

## One Suspend/Resume button

Trident's Devices page used to have separate **Suspend** and **Resume** buttons, one of them
always greyed out. It now has a single button that says **Suspend** or **Resume** depending on
the selected device's state, and follows it live, including when the device is put to sleep by
the power-saving timeout. The button is greyed out when suspending cannot work: the host
controller driver does not support it, or the hub the device is plugged into has no driver.

## Fewer stuck USB devices

When a USB device stalls, the library now recovers it, even for class drivers that never
did. You may see a line in the error log saying so.

## USB storage settings that stay as you set them

The compatibility switches of `massstorage.class` (Simple SCSI, Fix Capacity, Trim Inquiry and
so on) could change behind your back, and once they had, changing the class defaults no longer
reached that device. This release closes the gaps:

* **No Fallback is honoured everywhere.** With it ticked, the class no longer switches a
  workaround on by itself or saves one. When a device looks as if it needs one, the error log
  says which, once per plug-in - for example *"Simple SCSI" is probably needed for this device.
  Please check this.* The built-in workarounds for the few devices the class knows by name
  still apply.
* **Forget Device.** The settings window of a storage device has a new **Forget Device**
  button. It drops the settings saved for that one device, so the class defaults apply to it
  again. Trident's own data for the device, such as a custom name, is kept. (Trident's Config
  page could always remove such an entry; this is the short way.)
* **A changed NAK timeout reaches drives that are plugged in.** It used to wait for the next
  replug, and setting it to 0 did not switch it off on a running drive at all. (The UAS queue
  depth, the unit number and what is mounted still need a replug.)
* **USB in ROM:** the ROM stack starts before your settings can be read. Workarounds it
  picked up during that time could end up saved as if you had chosen them; they no longer do.
* **Built-in workarounds stay on.** The handful of devices the class knows by name (certain
  Genesys, Olympus and Prolific bridges, among others) lost their built-in workaround whenever
  settings were saved or loaded while they were attached. It now stays.

## One startup command

`PsdStackLoader <device> <unit>` now starts the whole stack, and the installer writes that one
line to `S:User-Startup`. `AddUSBHardware` and `AddUSBClasses` are no longer part of the
startup; an existing three-line startup keeps working.

## Bug fixes

* **USB Attached SCSI (UAS) drives** that reject a command no longer fail to mount with "NAK
  timeout" errors.
* **USB sticks and drives that stop answering** no longer hang their volume. The AROS line
  had added a "device is busy" retry for Bulk-Only devices: after a NAK timeout it raised the
  timeout to one or two minutes, tried again without resetting the device, and kept trying
  without limit. **That change is reverted.** A timeout is again an ordinary error: the device
  is reset, the command is tried once more, and then the error is reported. The NAK timeout
  you set is never changed for you, and its default for new installations is 30 seconds
  instead of 60.
* **Card readers and other multi-slot devices:** the compatibility switches of the first slot
  leaked into every other slot, and could be saved for them.
* **Drives that report a made-up geometry:** the automatic switch to Simple SCSI for them
  never took effect. It does now, unless No Fallback is ticked.
* **Trident, Config page:** long device entries were cut off at the end, which removed the
  serial number, the one part that tells two identical sticks apart. They are now shortened
  in the middle.
* **Serial adapters, printers and Palm devices:** a failed write could go unnoticed, because the
  wrong half of the connection was checked for errors. It is now reported.
* **Power saving:** many network and storage devices could never be put to sleep; they now
  can. A device that refuses to suspend is no longer asked again at every timeout.
* **USB audio:** a playing device could be put to sleep by the power-saving timeout. A running
  stream now keeps it awake.
* **French:** some Trident texts showed stray characters; fixed.
* **Composite devices** (two-interface keyboard/mouse receivers, headsets): after a resume,
  only the first interface came back to life; now all of them do.
* **Running a class driver as a program** (typing its name in the Shell) no longer crashes; it
  now returns an error.
* **ROM builds:** modules now report their true size, so Kickstart no longer rescans code it
  has already passed.

## Fixes ported from AROS

Poseidon is still developed in AROS, and fixes made there are brought over. The AROS commit
each one comes from is given in brackets.

* **USB audio:** a program that opened more AHI channels than the USB device has outputs - a
  four-channel module player on a stereo DAC, for instance - made AHI write past the end of its
  channel table. The class no longer replaces the channel count the program asked for.
  (`31794523`)
* **USB network adapters** (asixeth, cdceth, davicometh, ethwrap, moschipeth, pegasuseth,
  rndis): once a program had opened the device for exclusive use and closed it again, nothing
  else could open it - every later attempt failed with "unit busy" until the adapter was
  unplugged. Closing it now releases the exclusive claim. Not tested here. (`9a984adb`)
* **Trident in French:** the "Various Settings" heading on the Options page was shown in
  English although a translation existed. (translation repository, `1ac62187`)
* **Garbled copyright sign in About windows:** Trident, the device popup and the settings
  windows of the audio, mass-storage, HID control, boot keyboard, boot mouse, MIDI, Palm and
  raw-wrapper classes showed `ï¿½` where the © belongs, and the game-controller class showed
  `Â©`. The same goes for "Moiré" in the HID usage names. All non-ASCII characters in program
  text are now written so that no editor or tool can re-encode them, and the copyright notices
  use "(C)", which reads the same in every character set. (`717dd468`)
* **Devices missing behind a hub:** a hub that reports too short a power-on time was scanned
  too early, and a slow-starting device could be missed. External hubs now always get at least
  100 ms. (`16dc9e95`)
* **USB storage:** the capacity query is now retried once when a drive answers it with "unit
  attention" after a reset, like the class's other commands. (`3312e74c`)
* **Bluetooth dongles:** Broadcom dongles that use a vendor-specific interface class are now
  recognised; commands no longer block event reception; and event reception continues after a
  transfer error. Ported as they are; not tested here. (`ec7643e2`, `81516dcd`, `d02f90d5`)
* **USB in ROM without saved settings:** keyboard and mouse stayed on the boot classes, because
  the handover to `hid.class` only ran when a prefs file existed. It now runs on the first
  start from disk in every case. (`555fa3ae`)
* **Mouse wheel before `hid.class` takes over:** `bootmouse.class` now has wheel support on by
  default, and no longer reads a wheel byte the mouse did not send. A saved bootmouse setting
  is kept. (`555fa3ae`)
* **USB tethering (RNDIS):** `rndis.class` now binds the RNDIS interface instead of the whole
  device, and recognises the common 2/2/255 form as well as the wireless one. A composite
  device keeps its other interfaces for their own classes. (`4e1bd6ef`)
* **LAN78xx network adapters:** received data is now read through four requests at a time, and
  a busy receive path can no longer hold up sending. Ported without the upstream change to the
  chip's idle behaviour; not tested here. (`14ff79a6`)

# Release notes - Neptune 6.1 (released as Poseidon for AmigaOS 6.1)

Everything in this archive - `poseidon.library`, all 29 class drivers, Trident, USBEject
and the command-line tools - reports version **6.1**, followed by the CPU it was built
for.

**Upgrading from 6.0:** install the whole archive. Safe eject adds a `poseidon.library`
function that `massstorage.class`, Trident and USBEject call, and a new class against an
old library would guru. Your settings are untouched.

## An archive for your CPU

6.0 shipped one `-m68040 -mhard-float` build, which a 68020 or 68030 could not run at all.
6.1 ships **three archives - `-020`, `-040` and `-060`**, each with the usual `-serial`
diagnostic counterpart, and **none needs an FPU**. The `-020` archive runs on all three
CPUs, just untuned for the faster two.

All three carry the **same version number** - it is the library's ABI version, not the build
variant - so `Version LIBS:poseidon.library` is how you tell which one you installed:
`poseidon.library 6.1 (…) Poseidon for AmigaOS 68040`.

**Switching CPU variant needs the version requester.** Installing one variant over another
is a same-version copy, which the installer's version check skips. Run the Installer at the
*Average* or *Expert* user level, where it offers to overwrite, or delete the installed
files first.

## USB in ROM

On PiStorm/Emu68 the stack can now live inside a custom 2 MB Kickstart, which gets you a **USB
mouse and keyboard in the boot menu** and lets the machine **boot from a USB drive** - neither
of which is possible when the stack starts from `S:User-Startup`.

The kit is in the archive's **`ROM/` drawer**: the ROM startup resident, the build script and
`ROM-ReadMe.md`. You run it **on a PC** (Linux, or Windows with WSL) with Python and amitools,
feeding it your own Kickstart plus two files from the Emu68 driver archive. It is optional and reversible: nothing on the Amiga's hard drive changes, your normal
installation keeps working, and undoing it is one line in `config.txt`.

Because the drawer is for the PC, the Installer ignores it, and the `-serial` archives do not
carry it.

## Safely remove hardware

USB drives can now be ejected cleanly before you unplug them. **USBEject** (optional,
`SYS:WBStartup/`) keeps an *Eject* item per drive in its own **USB** menu on Workbench;
Workbench replacements emulate only the flat AppMenu, so the items land in **Tools**
instead (under **Directory Opus 5**, switch *Show Tools menu* on). Trident's Devices page
has an **Eject** button that needs no Workbench at all. Both are localized in the usual six
languages.

An eject flushes every volume and asks each filesystem to inhibit. **A filesystem that
reports a volume still in use vetoes the whole eject, and the requester names it** - nothing
is unmounted, so there is no half-ejected state. Otherwise the write cache is synced, the
drive stopped and its hub port switched off, and a requester confirms it is safe to pull.

Two things it cannot see. A filesystem that does not implement `Inhibit()` - some CD
handlers - cannot report itself busy, so the eject proceeds once its buffers are flushed;
the error log says so when this happens. And raw access below the filesystem, such as a
backup or imaging tool on `usbscsi.device`, is invisible to it, exactly as on other systems.
Close your files before ejecting a disc.

## MUI 3.8 is enough

6.0 required MUI 5 for Trident and the per-class settings dialogs. They now open on
**`muimaster.library` 19 and up** - MUI 3.8, MUI 4.0 and MUI 5 alike, with nothing given up
for it.

## Kickstart 3.1 is enough

The floor is now **Kickstart and Workbench 3.1**, whole distribution. The big one: `hid.class`
sent every keystroke and mouse movement with an `input.device` V47 command that older systems
rejected and dropped, unlogged - so below 3.2 **HID keyboards and mice did not work at all**. It
now falls back to the V40 command. Trident no longer requires `icon.library` 44 nor USBEject
`workbench.library` 45; a `lowlevel.library` older than 40.27 no longer risks memory corruption
when a gamepad binds; `datatypes.library` and `commodities.library` are optional; and `Install`
checks for Installer 43.3 up front.

Differences below 3.2: see **Known limitations** in `README.md`.

## A name and buffer count per filesystem

Mass storage used to apply one DOS name and one buffer count to everything it mounted, so a
CD came up as `UMSD3` among your USB sticks with hard-disk buffering. The *LUN Settings* page
now carries a *Mount name and buffers* row per filesystem - FAT, NTFS, exFAT, CD/DVD - and,
like everything there, **per LUN**, so each slot of a card reader can be named separately.
Out of the box discs mount as `UCD0` with 25 buffers and sticks stay in the `UMSD0…` sequence
with 100. RDB partitions are unaffected.

**Upgrading:** your existing name and buffer count carry over to *every* filesystem, so
mounts come up where they always did. Change the CD row if you want the new `UCD*` pool.

## exFAT sticks mount

Modern USB sticks - anything above 32 GB, and most of what you buy preformatted - are exFAT,
and mass storage previously recognized them only well enough to skip them. They now mount,
whether the stick is a superfloppy or carries an MBR or GPT partition, identified by its own
boot sector, so one mislabelled as NTFS still lands on the right handler.

**Two free downloads this archive does not contain are required:** `exFATFileSystem` in `L:`
(relan's libexfat, ported by Fredrik Wikström, 68k branch by Tobias Karlsson; read *and*
write) and `filesysbox.library` 53 or newer in `LIBS:`, which it runs on - a 68020 binary, so
exFAT needs an 020 or better. Both are configured out of the box; without them exFAT media
are skipped. Clearing a handler row is now the off switch for any filesystem.

**Eject exFAT drives before unplugging** - the handler writes a volume-clean flag on its way
out, and pulling the stick first leaves it marked dirty.

## Every disc ODFileSystem can read

A disc used to be refused unless it carried an ISO 9660 volume descriptor - all the old
`CDFileSystem` can read. Mass storage now recognises **ODFileSystem** by name and lets it
identify discs itself, so **High Sierra, UDF, HFS and HFS+** mount alongside ISO 9660 (Joliet
and Rock Ridge included), and an **audio CD** mounts with its tracks as playable WAV files. An
unreadable disc is still refused, and any other handler keeps the ISO-only check.

**ODFileSystem is not in this archive** - it is a free download (Stefan Reinauer's, BSD).
Fresh installs set the CD/DVD *DosType* to `CD01`, its own, and the configured handler now
takes precedence over an older CD filesystem in a controller ROM. Existing settings keep
working.

---

## Bug fixes

* **USB keyboard:** a key pressed for a command that then scrolls output for a while - Enter on
  a long `List`, say - could come back as several extra key presses once the command finished.
  The USB input tasks now run at a higher priority, so a busy console (or a task scheduler such
  as Executive) can no longer delay the key release.
* **USB mouse wheel:** scrolling under the same kind of load can no longer add extra steps.
* **USB keyboard:** Print Screen, Scroll Lock and Num Lock no longer act as a key that is never
  released, and pressing more keys than the keyboard can report no longer releases and re-presses
  the others.
* **USB keyboard + mouse combos:** Ctrl-Alt-Del is detected reliably.

# Release notes - Neptune 6.0 (released as Poseidon for AmigaOS 6.0)

The first release of this fork, published as **Poseidon for AmigaOS**: the AROS Poseidon
sources rebuilt for AmigaOS, and taken further.

Poseidon was Chris Hodges' USB stack for AmigaOS (2002-2009). In 2009 he placed the
sources into AROS, and the AROS Development Team has carried them forward since - gaining
a SuperSpeed hub class, more class drivers and a long tail of fixes. This fork starts from
that version (AROS commit `c01498ab`), rebuilt for **AmigaOS 3.2** on 68k.

**The port is only half of it.** Roughly as much of this release is new work that has no
counterpart in the AROS line: a second, purpose-built interface to the host
controller and the reworked SuperSpeed handling that rides on it, UAS mass storage over
bulk streams with several commands in flight and real error recovery, USB link power
management under your control, a rebuilt mounting layer, and the isochronous-audio and
suspend fixes. Everything below is the delta against that AROS baseline, and each section
says plainly whether it is new here or a port of something that was already there.

Everything in this archive - `poseidon.library`, all 29 class drivers, Trident and the
command-line tools - reports version **6.0**.

---

## What's new since the AROS 5.x line

### It runs on AmigaOS 3.2

**This is the port half.** The whole distribution was rebuilt as a native AmigaOS program
set: the AROS build system is gone, and with it the parts that only make sense on AROS -
AROS's own USB host controllers, the hosted virtual controller, and the Allwinner-specific
`felsunxi` class. What remains is 29 class drivers, the library, Trident and five shell
commands, plus an Installer script, icons, a datatype so Poseidon preset files show their
own icon, and Trident's translations (Czech, French, Italian, Polish, Russian, Spanish).

### Two host-controller interfaces

**New here.** Poseidon has always talked to a host-controller driver by filling in a
`struct IOUsbHWReq` and sending it - the classic V1/V2 request. It describes a transfer
the way the USB 1.1 and 2.0 controllers of its day wanted one: an address, an endpoint, a
buffer. A USB 3.0 controller wants something quite different. It keeps *contexts* - durable
per-device and per-endpoint state it is told once - and a transfer is then a tiny reference
to those contexts. Handed only classic requests, an xHCI driver has to reconstruct the
topology by watching the traffic go past and guessing what the stack is doing.

Poseidon addresses this with its **V3 interface**, designed by the AROS Development Team
with Chris Hodges, which carries the topology and SuperSpeed parameters with each transfer.
This fork took a different approach and **does not implement V3**: its own **context
interface** establishes a device and its endpoints once, up front, so the transfers stay
small. It is not part of Poseidon's API, and a V3 driver does not work with this stack.
It is what `xhci.device` 6.x speaks, and where everything below in this section comes from.

**The legacy interface stays, and stays frozen.** The classic V1+V2 `IOUsbHWReq` layout
and every `UHCMD_*`/`UHIOERR_*` value are untouched binary contract, because classic Amiga
USB cards - Deneb, Subway and friends - depend on them. The stack keeps a complete second
backend for that path; it is not a compatibility stub.

Both are confirmed working: **`xhci.device` 6.x** on the context interface, and
**`xhci.device` 5.x** on the legacy one. You tell the stack which driver to open, and it
asks that driver which interface it implements. On the legacy interface you get the
classic feature set - USB 2.0-style device handling, no `hubss.class` binding (so no
SuperSpeed hubs), no UAS bulk streams, and whatever link power management the driver
chooses to do on its own, with no control from Trident.

### USB 3.0 that behaves like USB 3.0

**New here**, on the context interface. A SuperSpeed device now reaches the stack *as* a
SuperSpeed device instead of being disguised as USB 2.0 on the way in, and the SuperSpeed
hub driver was largely rewritten around that: real SuperSpeed port status handling, warm
reset, and no leftover low/full-speed machinery that a USB 3 hub never needs.

**A USB 3 drive no longer shows up twice.** A USB 3 hub presents itself as two hubs - a
USB 2.0 half and a SuperSpeed half - and a SuperSpeed device appears on both. The two
halves are now recognised as one hub (they share a Container ID) and the duplicate is
dropped. The same race could also hang the machine while a device was being plugged in;
that is fixed too.

### Mass storage: UAS, and much faster

**New here.** The AROS line had the outline of a UAS transport; it is now a working one.
Several commands run on the drive at once over USB 3.0 bulk streams, with a **queue
depth** you can set in the settings, and UAS is preferred over the older BOT transport
when a drive offers both (the preference is a switch, so you can force BOT). Bulk streams
need the context interface; on the legacy one UAS falls back to one command at a time.

The class also stopped getting in its own way: reading geometry, mode pages, `HD_SCSICMD`
passthrough and seeks used to stall all block I/O while they ran, and no longer do. NAK
timeout handling was reworked, which mostly matters to CD and DVD drives that take their
time.

**Recovery instead of a hang.** When a command wedges, the class now aborts just that
command with a UAS task-management request; if the drive ignores that, it resets the
device. Previously a stuck command took the drive - and sometimes the machine - with it.

### Mounting, rewritten

**New here.** Every kind of medium is now mounted through the A4091 mounter (the partition
parser from `a4091.device`), which handles **RDB, MBR, GPT and superfloppy** disks from
one place. In the mass-storage settings you choose which handler to use for **FAT**,
**NTFS** and **CD/DVD** partitions, and audio CDs are recognised as such. The automount
switches - RDB, MBR/GPT, CD/DVD, and unmounting on removal - are all per-category.

### USB power management

**New here**, on the context interface: a **link power management** switch that lets an
idle link drop into a low-power state between transfers (U1/U2 on SuperSpeed, L1 on
High-Speed) and enables Latency Tolerance Messaging. Entry and exit are handled by the
controller and are invisible to transfers; turn it off if a device misbehaves when idle.
It applies immediately, both ways, and can be overridden per device. (A legacy-interface
driver may do link power management of its own accord - `xhci.device` 5.x does - but the
stack has no say in it and Trident's switch does nothing there.)

Poseidon's older power-saving suspend got a working-over alongside it: root hubs can now
be suspended, and remote wakeup is always armed before a device is put to sleep, so a
suspended keyboard or mouse brings its own link back up the moment you use it instead of
needing a replug. Devices that should not sleep - a mounted drive, an active HID device -
no longer do. Unplugging a device *while it was suspended* used to leave it lingering in
the stack; that is fixed.

### USB audio keeps playing

Rescanning the class drivers used to tear down isochronous transfers, which meant audio
stopped whenever the stack rescanned. The scan was reworked so it does not. A wrong
endpoint address the audio class sent on the wire - which `xhci.device` used to carry a
workaround for - was fixed at the source.

### "Use plain, factual messages"

*(Removed in 6.3 - the plain wording is now the only one.)*

**New here.** Poseidon traditionally reports itself with a certain amount of humour. In Trident,
*Various Settings → Logging Options → **Use plain, factual messages*** swaps every log
entry, popup and requester for a short factual one. It is **off** by default, so the
traditional wording is what you get unless you ask for otherwise, and it takes effect
immediately for new messages.

### Other fixes

- The HID class settings window no longer crashes when opened.
- Hubs cope with a device disappearing mid-operation instead of reporting a string of
  spurious errors.
- After a resume, hubs no longer submitted the same status-change request twice.
- Unknown hubs and devices get a sensible name in Trident instead of a blank one.
- A `TD_SEEK`/`TD_SEEK64` on a mass-storage unit used to send an uninitialised command to
  the drive.
