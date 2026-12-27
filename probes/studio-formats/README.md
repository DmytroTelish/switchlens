# Studio Lab 0.2.0

Use with Studio Switch 0.2.2. This version replaces the old manual video
trial in `switch/StudioLab/StudioLab.nro`. Only the service handles video.

While the display is ready, press A once. The app checks that only one
05ac:1114 device matches and that each USB Audio 2.0 streaming interface
(3 or 4, configuration 1) is available and idle before opening it. It
reads the configuration descriptor and available alternate settings,
then releases each interface. No configuration, alternate setting, volume,
route, or power changes are requested. No audio stream is opened over USB
and no microphone samples are collected. The scan can temporarily occupy
a free interface. Stay in the app and wait for release before sleeping.
If it halts, exit and disconnect.

Y plays two quiet pulses via the default system output. Plus exits.
Logs go to `switch/StudioLab/formats-NNN.txt`. A PCM playback format
describes a possible data layout. Only hearing a test confirms sound.

See the [field test](../../studio/README.md) and the powered video workflow
for hardware steps and build checks.
