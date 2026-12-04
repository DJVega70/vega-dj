# Third-party code

- **JUCE 8** (https://juce.com) - application framework, audio I/O, MIDI, file formats. Used under the GPLv3 option of its licence.
- **Rubber Band Library** (https://breakfastquay.com/rubberband/) - time-stretching / pitch-shifting for KEY LOCK and KEY SHIFT. GPL v2 or later.
- **demucs.cpp** (https://github.com/sevagh/demucs.cpp, MIT) and **Eigen** (MPL-2.0) - stem separation. The Demucs v4 weights (Meta, research / non-commercial use) are downloaded on first use, not shipped.
- **Steinberg ASIO SDK** (optional, fetched at build time) - lets the app open the Pioneer DDJ-1000 ASIO driver. ASIO is a trademark of Steinberg Media Technologies GmbH.

Because Rubber Band and JUCE are used under the GPL, Vega Productions DJ is distributed under the GNU GPL v3 (see LICENSE).

Pioneer DJ, DDJ-1000 and rekordbox are trademarks of AlphaTheta Corporation. djay is a trademark of Algoriddim GmbH.
Vega Productions DJ is an independent project and is not affiliated with either company.

## Ableton Link
https://github.com/Ableton/link (Link-4.1.1), GNU GPL v2 or later. Copyright Ableton AG. Bundles asio standalone (Boost Software License 1.0).
Ableton Link and the Link logo are trademarks of Ableton AG.

## VST3 hosting
Uses JUCE's VST3 hosting and the VST3 SDK headers included with JUCE (Steinberg Media Technologies GmbH, under the SDK's own licence).
VST is a registered trademark of Steinberg Media Technologies GmbH.

## rekordcrate (USB export helper)
https://github.com/Holzhaus/rekordcrate (commit 82a6077), Mozilla Public License 2.0. Copyright Jan Holthuis and contributors.
Used by VegaUsbExport to write and read the Pioneer device database (export.pdb). The source is available at the link above.
The rekordbox export format was reverse-engineered by James Elliott, Henry Betts, Fabian Lesniak and others
(https://djl-analysis.deepsymmetry.org/rekordbox-export-analysis/). rekordbox, CDJ and Pioneer DJ are trademarks of AlphaTheta Corporation.
