# Forzavista for Forza Horizon 2 Presents Fast & Furious

Furious Garage's Forzavista (FH2-FuriousGarage), ported to Fast & Furious (the 27 Jul 2015 exe) as a mod for Extra
Options. MIT licensed (see [LICENSE](LICENSE)).

## What it does

Y on a car in the garage (the page with Get In Car) walks round it:

- The left stick walks round the car, the right stick looks. Pins mark the car's parts; the one in the middle of the
  screen shows its icon, and A works it: doors, bonnet, boot, roof, spoilers (raised ones like the Veyron's too),
  vents, the headlights (pop-ups with them).
- With a front door open, A on the seat glides you into the driver's seat. There: A starts or stops the engine, X the
  headlights, Y the wipers, RB the hazards, RT the gas, View takes a photo (Photo Mode from your seat, back in the seat
  after it), the right stick looks round; B gets out.
- The car gets its showroom (Autovista) models while you look at it, its headlights show by day, and its digital dash
  (the McLaren P1's, for one) is drawn in the seat.
- B leaves Forzavista. The help bar's words are in all 15 of Extra Options' languages.

## Install

Needs Extra Options for Fast & Furious. Copy the `Forzavista` folder into
`mods\Forza Horizon 2 Presents Fast & Furious\` beside `azimuth.exe`:

```
mods\Forza Horizon 2 Presents Fast & Furious\Forzavista\
    plugins\FH2FFForzavista.dll
    media\UI\Textures\Forzavista\pin_*.swatchbin
```

Extra Options adds it to `loadorder.txt` the next time the game starts; a `#` before its line turns it off. Photo Mode
from the seat uses Extra Options' garage Photo Mode (`[GaragePhoto] On=1`); without it, View in the seat does nothing.

## Build

`python build.py <zig.exe>` makes `dist\Forzavista` (the folder above). `forzavista_data.h` is made by
`make_data.py` from Furious Garage's spots (`tools/garage/vista_pins.py` on the game's car zips), the game's
`gamedbRC.slt` and Furious Garage's translations (`l10n`); it's checked in, so the build doesn't need them.

## Credits

Furious Garage and its Forzavista: Bartholomew Ho (FH2-FuriousGarage). The pins' pictures are Furious Garage's (made from
Forza Horizon 3's Autovista icons). Fast & Furious addresses, the showroom models, the dash and the seat's Photo Mode
were worked out for this port.
