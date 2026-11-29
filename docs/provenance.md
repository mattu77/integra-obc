# Provenance

Integra OBC is an independent implementation written for interoperability. This repository
contains no Vizrt code, binaries, icons, images, fonts or documentation text. All icons are
our own flat SVG drawings. Plugin icons may be fetched from the user's own running engine at
run time (binary port 6998); they are only kept in memory.

What the implementation is based on:
- the vendor's public documentation (the guides and command, script and plugin references);
- observation of a licensed copy at work on our own test scenes: the traffic of its command
  and asset-server protocols, the files it saves and the frames it renders;
- in a few places where behaviour needed for interoperability could not be observed, a
  static reading of the original programs limited to that information (names, command
  strings, format tokens, one outline rule of a geometry plugin). No code was copied.

The findings were written down as specifications, and the code was written from those
specifications. The specifications and the recorded test vectors are kept outside this
repository; paths that begin with `specs/` in this file and in source comments refer to
them, and the tests that replay recorded vectors are built only where they are present.

### Engine data

A scene saved by OBC starts from a template of an empty scene, and the plugin list comes from
a catalogue. This repository has OBC's own: templates built by `src/native/OwnTemplates.cpp`
from the fields OBC understands, a catalogue made from OBC's own plugin modules, and a
generated sky as the default environment. Small V3 and V4 scenes saved from OBC's own
templates (geometry, materials, text, alpha, key) were loaded in Viz Engine 5.3, read back
with the same values and saved again by it; rendering there and larger scenes are untested.

A build can use data recorded from a licensed engine instead (the `OBC_ENGINE_DATA` CMake
option, on when `resources/native/tpl_v4.vdb` exists). That data is not part of this
repository.
