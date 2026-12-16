# tools/projector

Some Flash games were sold as a projector: one Windows `.exe` that is the Flash Player with the game's SWF after it
(Lume is one). `extract_swf.py` takes the SWF out, so the rest of Flashporter (swf_survey, swfexport, as2c/as3c) can
read it. Nothing in the file is run, and only the Python 3 standard library is used.

```
python tools/projector/extract_swf.py Game.exe game.swf          # as it is in the file (FWS, CWS or ZWS)
python tools/projector/extract_swf.py Game.exe game.swf --fws    # uncompressed
python tools/projector/extract_swf.py Game.exe --list            # every SWF found, nothing written
```

How the SWF is found:

| | |
|---|---|
| Adobe's trailer | a Windows projector ends with `0xFA123456` and the SWF's length (u32, little endian each); a classic Mac projector (a PEF file starting with `Joy!`) ends with the length and then `0xFA123456` (big endian each). The SWF is the bytes just before. Read first. FWS, CWS and ZWS. |
| search | when there is no trailer (another wrapper, a file cut short), every `FWS` and `CWS` header in the file is tried. A movie counts only when it reads whole: a CWS inflates to exactly the size its header says, and the tags run to an End tag at the end of the body. The largest is taken, because the player holds small SWFs of its own. A SWF inside a larger one is not a candidate. |

What is not handled:

- ZWS (LZMA) is read only through the trailer: writers disagree on what its compressed length counts, so a ZWS movie's
  end can't be found by searching.
- A Mac OS X projector (`.app`) needs no tool: the SWF is a file of its own in `Contents/Resources`.
- A projector packed by an EXE packer (UPX and the like) has to be unpacked first; the search finds nothing in it.

Tests: `python tools/projector/test_extract_swf.py` (projectors built in the test).
