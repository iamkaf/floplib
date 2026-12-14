# land/remote.sh: the shell side of land/remote.py, sent with every call
# and run as root in the remote's WSL distribution. Kept short: it travels
# base64-encoded on cmd.exe's command line (8191 characters). remote.py
# sets H, the game's folder there, and drops the comment lines.
H=/srv/game
PACKAGES="gcc clang lld llvm compiler-rt libasan libubsan python3 git make ninja-build mtools dosfstools
 libpng-devel zlib-devel ffmpeg-free gawk sed grep coreutils bc python3-pillow zip unzip xorg-x11-server-Xvfb procps-ng psmisc findutils which file diffutils patch xz zstd tar util-linux binutils"

setup() {
    dnf -y -q install $PACKAGES $EXTRA || return 1
    mkdir -p $H/jobs $H/store
    [ -d $H/mirror.git ] || git init -q --bare $H/mirror.git
}

job_run() {    # ID SHA KEEP CLASS WAIT CMD [GETS]: CMD in a tree of SHA, niced; its status.
               # ID.in.tar, if the caller sent one, unpacked in the tree first; GETS,
               # paths in the tree, packed after into ID.out.tar for the caller.
    id=$1 d=$H/jobs/$1 w=
    # Its turn, by class: one lane's check at a time (the check token, waited
    # for WAIT s, else 198: the caller runs it itself), main's check its own,
    # the full check the check token for as long as it takes, idle work at
    # SCHED_IDLE.
    echo "[$4] waiting" > "$d.cmd"; echo $$ > "$d.pid"
    case $4 in
    check|full) exec 5>$H/check.lock; flock -w "$5" 5 || { rm -f "$d.pid" "$d.cmd"; echo "remote: full, waited $5 s"; exit 198; } ;;
    main) exec 5>$H/main.lock; flock -w "$5" 5 || { rm -f "$d.pid" "$d.cmd"; echo "remote: full, waited $5 s"; exit 198; } ;;
    esac
    git -C $H/mirror.git cat-file -e "$2^{commit}" 2>/dev/null || { echo "remote: no $2 here"; exit 199; }
    git -C $H/mirror.git update-ref -d "refs/jobs/$id"
    # A slot's tree, its build/ kept from the last job: a lane's build is then
    # seconds, as in its own worktree. Else (all busy, or KEEP) a new one.
    mkdir -p $H/slots
    for n in 0 1 2 3 4 5 6 7; do
        [ "$3" = 1 ] && break
        exec 4>$H/slots/$n.lock
        flock -n 4 || continue
        w=$H/slots/$n
        # Ours now: what still runs in it is an earlier job's, left behind,
        # which would build beside this one (but the store's compiler server).
        for p in /proc/[0-9]*; do case $(readlink $p/cwd) in $w|$w/*) grep -qa game/floplib/check/memo/cc $p/cmdline || kill -9 ${p#/proc/};; esac; done 2>/dev/null
        [ -e $w/.git ] || git -C $H/mirror.git worktree add -q --detach $w "$2" || exit 125
        git -C $w checkout -q -f --detach "$2" && git -C $w clean -q -f -d || exit 125
        break
    done
    [ -n "$w" ] || { w=$d; git -C $H/mirror.git worktree add -q --detach "$w" "$2" || exit 125; }
    # The checks first: what a lane or main waits on, against its cap, at
    # the distribution's own priority; other work (a lane's recordings,
    # films, measurements) below them; idle work only on what is left.
    case $4 in
    check|main|full) low="nice -n 0" ;;
    idle) low="chrt -i 0 nice -n 19" ;;
    *) low="nice -n 19" ;;
    esac
    printf '[%s] %s\n' "$4" "$6" > "$d.cmd"
    cd "$w"
    [ -f "$d.in.tar" ] && { tar -xf "$d.in.tar" || exit 125; }
    FLOP_STORE=$H/store FLOP_REMOTE=1 FLOP_WORKER=here setsid $low sh -c "$6" </dev/null 4>&- 5>&- &
    pid=$!
    echo $pid > "$d.pid"
    # stdin is the caller's: its end means the caller has gone, and the job goes too.
    exec 3<&0
    ( cat <&3 >/dev/null; kill -TERM -$pid; sleep 5; kill -KILL -$pid ) 2>/dev/null 4>&- 5>&- &
    watch=$!
    wait $pid
    code=$?
    pkill -P $watch 2>/dev/null; kill $watch 2>/dev/null
    [ -n "$7" ] && eval "tar -cf $d.out.tar --ignore-failed-read -- $7" 2>/dev/null
    # what the caller sent goes, so the slot's next job does not meet it
    [ -f "$d.in.tar" ] && tar -tf "$d.in.tar" | cut -d/ -f1 | sort -u | (cd "$w" && xargs -r rm -rf --)
    rm -f "$d.in.tar"
    cd $H
    [ "$3" = 1 ] || job_drop "$id"
    rm -f "$d.pid"
    exit $code
}

job_drop() {   # ID: its worktree and its notes
    [ -e "$H/jobs/$1/.git" ] && git -C $H/mirror.git worktree remove --force "$H/jobs/$1" 2>/dev/null
    rm -rf "$H/jobs/$1" "$H/jobs/$1.cmd"
}

job_list() {   # each running job: ID SECONDS CMD; a dead one's leftovers cleared
    now=$(date +%s)
    for f in $H/jobs/*.pid; do
        [ -e "$f" ] || continue
        id=$(basename "$f" .pid)
        if kill -0 "$(cat "$f")" 2>/dev/null; then
            echo "$id $((now - $(stat -c %Y "$f"))) s: $(cat $H/jobs/$id.cmd 2>/dev/null)"
        else
            rm -f "$f"; job_drop "$id"
        fi
    done
    find $H/jobs -maxdepth 1 -name '*.tar' -mmin +60 -delete     # files a caller never came for
    git -C $H/mirror.git worktree prune
}

job_stop_all() {
    for f in $H/jobs/*.pid; do
        [ -e "$f" ] && kill -TERM -"$(cat "$f")" 2>/dev/null
    done
    sleep 2
    for f in $H/jobs/*.pid; do
        [ -e "$f" ] || continue
        kill -KILL -"$(cat "$f")" 2>/dev/null
        rm -f "$f"; job_drop "$(basename "$f" .pid)"
    done
    for d in $H/jobs/*/; do [ -d "$d" ] && job_drop "$(basename "$d")"; done
    git -C $H/mirror.git worktree prune
}

usage() {
    echo "its folder holds $(du -sh $H 2>/dev/null | cut -f1): mirror $(du -sh $H/mirror.git | cut -f1), store $(du -sh $H/store | cut -f1), slots $(du -sh $H/slots | cut -f1)"
}
