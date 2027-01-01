"""Makes InterTabular-*.ttf from Inter-*.ttf: the digits all get the same width (Inter's own "tnum" glyphs), so a
number that changes does not jitter. JUCE 8.0.0 cannot switch OpenType features on, so the glyphs are mapped directly.
Only Latin is kept. Needs fontTools: pip install fonttools, then run this file in its folder."""
from pathlib import Path

from fontTools import subset
from fontTools.ttLib import TTFont

here = Path(__file__).parent
for weight in ("Regular", "SemiBold"):
    font = TTFont(here / f"Inter-{weight}.ttf")

    gsub = font["GSUB"].table
    tabular = {}
    for record in gsub.FeatureList.FeatureRecord:
        if record.FeatureTag == "tnum":
            for index in record.Feature.LookupListIndex:
                for table in gsub.LookupList.Lookup[index].SubTable:
                    tabular.update(getattr(getattr(table, "ExtSubTable", table), "mapping", {}))

    for table in font["cmap"].tables:
        for code in range(ord("0"), ord("9") + 1):
            if code in getattr(table, "cmap", {}):
                glyph = table.cmap[code]
                table.cmap[code] = tabular.get(glyph, glyph)   # (tables can share one mapping)

    options = subset.Options()
    options.layout_features = ["kern", "ccmp", "mark"]
    options.name_IDs = ["*"]
    options.hinting = False
    subsetter = subset.Subsetter(options)
    subsetter.populate(unicodes=[*range(0x20, 0x17F), 0x2026, 0x2030, 0x2212, 0x221E, 0x2248])
    subsetter.subset(font)

    for record in font["name"].names:
        if record.nameID in (1, 3, 4, 6, 16):
            record.string = record.toUnicode().replace("Inter", "InterTabular" if record.nameID == 6 else "Inter Tabular", 1)
    font.save(here / f"InterTabular-{weight}.ttf")
