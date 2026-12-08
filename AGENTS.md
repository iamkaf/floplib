# How we work

floplib is the SDK every one of Kaf's floppy games is built on (Kaf, 7 Dec: every game goes on a floppy). A session starts with no memory: read this file and `README.md`.

- **What belongs here:** only what any game would want. Nothing in floplib names a game, a world or a story; a game's names come from its own manifest.
- **Who uses it:** the games in `README.md`'s history line, checked out beside this repo, each pinning one commit of floplib by hash: a file naming the commit and each file's sha256, as `heddle/heddle.sha256` pins Heddle here.
- **Its own name only:** nothing here names a game but that history line (`grep -ri` for each game's name finds only it).
- **How it grows:** a piece moves here when a game needs something another game has. The game it came from moves onto the copy here in the same piece of work, and both still build.
- **Rules it keeps:** freestanding C, no C library; native executables only; Linux cannot be dropped, Windows wanted; a core never calls the OS and is deterministic.
- **Kaf** uses they/them. Answer first, keep it short.
- **Git:** commit as `Kaf <53307144+iamkaf@users.noreply.github.com>`. Pushing, and making the GitHub repo, need Kaf's word.
- **No Wine on kaffe** (it builds a prefix in Kaf's home, and spins). A Windows build runs on Glass, and only when a task says so.
- **Several lanes share this checkout.** Commit your own files by named path as you go. Never `stash`, `reset`, `checkout`, `clean` or `add -A` here: uncommitted files that aren't yours are another lane's work. To pin floplib into a game while the tree is dirty, pin from a clean worktree of a commit: `git -C ~/code/floplib worktree add --detach "$TMP/floplib-pin" <commit>`, then the game's pin script with that path (`tools/make/floplib-pin "$TMP/floplib-pin"` in Pinion), then `git worktree remove` it.
