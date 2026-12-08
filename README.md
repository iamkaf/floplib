# floplib

<p>
  <picture><source media="(prefers-color-scheme: dark)" srcset="https://shieldcn.dev/badge/Disk-1.44_MB_floppy-f59e0b.svg?logo=lu:Save&amp;variant=secondary&amp;mode=dark" /><img alt="Games on one 1.44 MB floppy" src="https://shieldcn.dev/badge/Disk-1.44_MB_floppy-f59e0b.svg?logo=lu:Save&amp;variant=secondary&amp;mode=light" /></picture>
  <picture><source media="(prefers-color-scheme: dark)" srcset="https://shieldcn.dev/badge/Written_in-freestanding_C-a78bfa.svg?logo=lu:Code&amp;variant=secondary&amp;mode=dark" /><img alt="Written in freestanding C" src="https://shieldcn.dev/badge/Written_in-freestanding_C-a78bfa.svg?logo=lu:Code&amp;variant=secondary&amp;mode=light" /></picture>
</p>

The SDK for making whole games that ship on one 1.44 MB floppy disk and run natively from it, on Linux and Windows.

A game is a freestanding C core that never calls the OS: each tick it takes the player's input and gives back one picture and one slice of sound, the same every time for the same inputs. floplib gives it the thin shells that own the window, the sound and the pads on each system, and the tools that pack, check, replay and put the game on a disk.

It is being drawn out of [Pinion](https://github.com/iamkaf/pinion), an open-world RPG on a floppy, for [Racing Stars](https://github.com/iamkaf/racing-stars), a 3D racing game. Nothing is here yet.
