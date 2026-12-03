SKK-JISYO.M -- the SKK Development Team's medium-size Japanese dictionary,
kana readings to Kanji, unchanged (EUC-JP).

Source:   https://github.com/skk-dev/dict, SKK-JISYO.M at 0a164e6b990c
          sha256 b7758c1d8f89ee3dd98a059542ac5c4db076a818c64cc0bec13ad92a71ba925f
Licence:  GNU General Public License, version 2 or (at your option) any
          later version -- the file's own header says so -- as RetroWP is.
          Copyright (C) 1988-2004 Masahiko Sato, Hironobu Takahashi and the
          others its header names; maintained by the SKK Development Team.

tools/make_kana_dict.py turns it into WPSKK.DIC, the file RetroWP's
Japanese input looks readings up in (engine/include/kanadict.h). The
bigger SKK-JISYO.ML (950 KB) or SKK-JISYO.L (4.5 MB) from the same place
go through the same tool for a machine with a hard disk:

    python3 tools/make_kana_dict.py SKK-JISYO.ML WPSKK.DIC
