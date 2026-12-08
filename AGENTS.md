# How we work

floplib is the SDK every one of Kaf's floppy games is built on (Kaf, 7 Dec: every game goes on a floppy). A session starts with no memory: read this file and `README.md`.

- **What belongs here:** only what any game would want. Nothing in floplib names a game, a world or a story; a game's names come from its own manifest.
- **Who uses it:** Pinion (`~/code/pinion`) and Racing Stars (`~/code/racing-stars`), each pinning one commit of floplib by hash, as Pinion pins Heddle (`tools/make/heddle.sha256` there).
- **How it grows:** a piece moves here when a game needs something another game has. The game it came from moves onto the copy here in the same piece of work, and both still build.
- **Rules it keeps:** freestanding C, no C library; native executables only; Linux cannot be dropped, Windows wanted; a core never calls the OS and is deterministic.
- **Kaf** uses they/them. Answer first, keep it short.
- **Git:** commit as `Kaf <53307144+iamkaf@users.noreply.github.com>`. Pushing, and making the GitHub repo, need Kaf's word.
