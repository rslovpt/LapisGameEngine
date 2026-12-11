Fonts baked into Engine/Source/Lapis/UI/FontData.h (ASCII 32-126, signed
distance fields) by Tools/Generators/generate_font.py:

  0  UI       Roboto Regular   (SIL Open Font License 1.1, OFL-Roboto.txt)
  1  code     DejaVu Sans Mono (Bitstream Vera / DejaVu license, LICENSE-DejaVu.txt)
  2  UI bold  Roboto Bold      (SIL Open Font License 1.1, OFL-Roboto.txt)

Regenerate:
  python3 Tools/Generators/generate_font.py "Roboto[wdth,wght].ttf:Regular" \
      DejaVuSansMono.ttf "Roboto[wdth,wght].ttf:Bold" Engine/Source/Lapis/UI/FontData.h
