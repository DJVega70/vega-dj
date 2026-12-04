# Third-party code

- **JUCE 8** (https://juce.com) - application framework, audio I/O, MIDI, file formats. Used under the GPLv3 option of its licence.
- **Rubber Band Library** (https://breakfastquay.com/rubberband/) - time-stretching / pitch-shifting for KEY LOCK and KEY SHIFT. GPL v2 or later.
- **demucs.cpp** (https://github.com/sevagh/demucs.cpp, MIT) and **Eigen** (MPL-2.0) - stem separation. The Demucs v4 weights (Meta, research / non-commercial use) are downloaded on first use, not shipped.
- **Steinberg ASIO SDK** (optional, fetched at build time) - lets the app open the Pioneer DDJ-1000 ASIO driver. ASIO is a trademark of Steinberg Media Technologies GmbH.

Because Rubber Band and JUCE are used under the GPL, Vega Productions DJ is distributed under the GNU GPL v3 (see LICENSE).

Pioneer DJ, DDJ-1000 and rekordbox are trademarks of AlphaTheta Corporation. djay is a trademark of Algoriddim GmbH.
Vega Productions DJ is an independent project and is not affiliated with either company.
