# MoonX360 v0.2.7

MoonX360 v0.2.7 brings a quicker path from opening the app to picking a game, new interface languages, and an expanded decoder.

### Startup and interface

- The MoonX360 logo is visible on the first splash frame. Startup does less duplicate disk work, and large custom wallpapers can finish loading after the menu opens.
- Easy Connect opens the Library after the first pairing PIN is approved. Controller and connection diagnostics are available from Settings.
- Aurora with animated Contours, the Computers home view and a grid Library are the defaults on new installations. Menu transitions are shorter, and Classic remains selectable.
- Use Left and Right to change the stream profile. CRT (640?480) returns to the main list alongside the everyday presets and saved profiles.

### Languages and typing

- Automatic language follows the Xbox setting. French, German, Italian, Polish and Russian join English, Spanish and Brazilian Portuguese.
- Use the local QR keyboard to type supported fields from a phone on the same network.

### Decoder and performance

- Added an experimental 1080p60 MPEG-2 profile for hosts that advertise MPEG-2 streaming, with Xenon VMX transform and motion-compensation improvements. The newer coefficient reader and related optimizations are available through the experimental CPU optimization setting.
- H.264 keeps the low-latency presentation pipeline and adds CABAC and slice scheduling refinements. The experimental 1080p60 H.264 Lean profile targets software encoding with the ultrafast preset.
- Sustained 1080p60 depends on the host and content. The published v0.2.6 performance measurements are a reference for that build.

### Install or upgrade

Extract the **MoonX360** folder from the ZIP and open **default.xex** on the Xbox 360. To update an existing install, replace **default.xex** and keep the **moonlight/** folder with your settings, saved PCs, profiles and pairing data. See the bundled **MIGRATION.txt** if you use Aurora shortcuts.

The new splash was captured on Xbox 360 during development. This package passed the desktop and XEX checks listed in the bundled validation report. The exact release binary still awaits a hardware timing run.
