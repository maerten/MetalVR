# The controllers of MetalVR's home

`share/controllers/*.mvrc` are what `metalvrd` draws in its home (`daemon/controller_model.h`).

- `sculpt/`: the Quest 2, Quest 3, Quest Pro, Rift, Rift S and Index controllers, drawn from formulas. Build the two
  helpers, then `sculpt/all.sh [model...]`, which writes the models to `out/` and a picture of each to `ref/`:

  ```
  clang++ -std=c++20 -O3 -o reduce reduce.cpp
  clang++ -std=c++20 -fobjc-arc -O3 -o view view.mm -framework Foundation -framework ImageIO -framework CoreGraphics
  ```
- `place.cpp`, `cut.cpp`, `reduce.cpp`, `packps.mm`: turn a scan of a PlayStation VR2 Sense controller into its `.mvrc`
  and SteamVR's render model (`steamvr/metalvr/resources/rendermodels`).
