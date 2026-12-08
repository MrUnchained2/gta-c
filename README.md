# Grand Theft Cart

A tiny GTA-style open-world game written in pure C99. No libraries, no
graphics framework — just a terminal and ANSI escape codes.

## Features

- Procedurally generated city: road grid, sidewalks, building blocks,
  parks and a lake (new layout every run)
- Walk around freely in an open world (160x120 tiles)
- Steal parked cars with `E`, drive around, run from the law
- AI traffic driving around, pedestrians that wander (and flee when you
  drive at them)
- Wanted level (1-5 stars): run someone over and police cars spawn and
  chase you; get busted and you lose half your cash
- `$` pickups scattered around town to earn money
- Minimap, health, cash and wanted-level HUD

## Build & run

```sh
make
./gtac
```

Needs a terminal that supports ANSI 256 colors (Linux/macOS terminals,
Windows Terminal with WSL, etc.). Press `Q` to quit.

## Controls

| Key   | Action                |
|-------|-----------------------|
| W A S D | walk / steer car    |
| E     | enter / exit car      |
| Q     | quit                  |
