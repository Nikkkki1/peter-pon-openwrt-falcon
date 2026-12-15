# Nokia G-010G-D

**What helps most:** the ONT's own print of its MIB upload. A single capture settles every uploaded value we lack: the UNI,
the cards, the T-CONTs, the queues and the schedulers.

**The way in:** the commands below run on the ONT's shell. **We do not know yet how to reach that shell.** If you know,
say so in the "data from my original ONT" form, without any password.

## On its shell
1. Make the OMCI manager print every MIB upload answer:
   ```sh
   omcli omciMgr setmibdisplay true
   ```
2. Unplug the fibre from the ONT and plug it back in. Wait until the ONT is registered, then wait 2 more minutes.
3. Print the system log and save all of it as a text file. **It contains the ONT's serial number.**
   ```sh
   logread
   ```
4. Turn the print off again:
   ```sh
   omcli omciMgr setmibdisplay false
   ```

## Never run
- Other `omcli` commands that set something.
- `reboot`, or anything that writes the flash or the boot settings.

## Hand it over
Put the fibre back on the module. Open the module's form ([where it is](README.md#where-the-form-is)), **"Send data from my
original ONT…"**, and pick the file.
- What the module reads as OMCI messages is scrubbed of serial numbers, passwords and addresses.
- Anything else can be sent sealed: tick "Send it sealed" (at most 2 MB), and only the project can open it.

Never paste it into an issue or a chat.
