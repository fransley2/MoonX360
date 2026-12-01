# Set up MoonX360

1. Run Sunshine or a compatible GameStream host on your PC and enable H.264 encoding.
2. Copy the executable from the [release](https://github.com/fransley2/MoonX360/releases) to a writable folder on the Xbox 360 HDD or USB storage.
3. Launch **default.xex** from Aurora. The **Computers** screen searches automatically when there is no saved pairing. Use **Pair new PC** to enter an address by hand.
4. Select the PC, and enter the displayed PIN at the host. The **Library** opens after pairing. Choose **New PIN** if the code expires.

Keep the **moonlight** data folder when updating. Use [Aurora shortcuts](AURORA_DIRECT_LAUNCH.md) to launch a host app directly from Aurora. See the [build guide](BUILD.md) for source builds.

## Sunshine and MPEG-2

On the host PC, open the Sunshine web UI. Go to **Configuration → Advanced → MPEG-2 Support**, select **Sunshine will advertise support for MPEG-2/H.262 video**, and save and apply. This sets `mpeg2_mode = 2`. Use **Auto** for the encoder on the first test. If the setting is missing, use H.264 with that host build. [Official Sunshine configuration guide](https://github.com/LizardByte/Sunshine/blob/master/docs/configuration.md#mpeg2_mode)

In MoonX360, end the stream, open **Stream → Video → Decoding → Video codec**, select **MPEG-2**, and reconnect. Start at **720p / 60 FPS / 10 Mbps** over Ethernet and compare the same scene in H.264 and MPEG-2. Lower bitrate if the network loses packets. Use H.264 if the host struggles to encode MPEG-2.
