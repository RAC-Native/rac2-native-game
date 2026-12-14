# What RAC2 lacks beside RAC1

`native/1.0` against rac1-native, 2026-12-14, by what a player notices first. Read from both repositories' code and docs, not
played side by side. RAC1's names are its docs' (`docs/settings.md`, `docs/input.md`, `docs/enhancements.md`).

Already there: Display's rows (window, monitor, V-Sync, cap, render resolution, aspect, field of view, anti-aliasing, HUD width,
level of detail, texture detail, GPU), Game Speed, Language with the other discs' voices, rebinding for pad, keyboard and mouse,
ambient occlusion, RAC1's saves found for the original's bonus.

| # | What is missing | RAC1 | RAC2 now | Waits for |
|---|---|---|---|---|
| 1 | The world drawn by the engine: wide view without missing objects, a lighter frame | on `native/world-renderer`, off by default | ties read and prepared, not drawn yet | the link to the game (work under way) |
| 2 | Reported picture and play faults still open: pieces of terrain that spike (issue 26), colours on some mobys (28), moving things stretched near the camera, hits too close together (29, not reproduced) | fixed as reported | open; 26's cause, objects drawn by the VU1 path, is part of 1 | 26: item 1; 29: a log from the player |
| 3 | Our settings in the title menu: today Display, Graphics, Controls and Language are only in the pause menu | all its pages in both menus | in the title menu's Options too: written, being tested | nothing |
| 4 | Leaving the game from its own menus | Exit in the main menu | Options > Exit to Desktop in the pause menu written, being tested; not in the title menu (3) | nothing |
| 5 | An Advanced page: Skip Cutscenes, Quick Select pause, three rings, Movement and Aiming choices, Buy All Ammo, Fades | yes, kept with each save; New Game asks Original or Modern | the page with Skip Cutscenes and the Quick Select pause written, being tested; kept in settings.ini | the game's code for each (Skip Cutscenes and the pause are the small ones); their place beside the save |
| 6 | Mouse: the wheel, next and previous weapon, the camera turned directly by the mouse, aim sensitivity | yes | the mouse is a stick; the wheel does nothing | wheel: nothing; the rest: the camera's and the quick select's code |
| 7 | Enhanced graphics: sun and shadows, secondary lights, surface detail, water reflections, sun rays, grass, particles | yes | ambient occlusion only | item 1, then the engine's lights and materials |
| 8 | Pad: vibration Low / High, the DualSense's triggers and light bar | yes | vibration Off, Low, High; nothing of the DualSense's own | nothing |
| 9 | Sound: 5.1, 7.1, the high-precision mix | yes | stereo | the engine's share of RAC1's sound code |
| 10 | Saves: conversion from and to memory card images, our settings kept beside each save | yes | the game's own saves; conversion not found | nothing; 5 for the settings |
| 11 | Bug Fixes page, the game's later fixes as options | yes | none | a list of RAC2's own bugs first |
| 12 | Movie subtitles in the PC's languages | yes | the game's own only | nothing |
| 13 | Update check in the game | yes | the launcher's | to decide: the launcher may be enough |
| 14 | The European and Japanese discs as the game itself | the European Platinum runs | voices only, the game is the North American one | much work, later |
| 15 | Co-op, online, mods | under way or done | none | by plan, after the single player is on the engine |

Order of work beside 1: 4, 6 (the wheel), 3, 5 (Skip Cutscenes, the quick select's pause), 8, 10.
