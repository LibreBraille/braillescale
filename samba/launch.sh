#!/bin/sh
# Fixed private backend interface. Called only by the root controller.
set -eu
PATH=/sbin:/bin:/usr/sbin:/usr/bin
export PATH
umask 077
APP=/mnt/user/.owner-apps/braillescale
BASE=$APP/samba
ROOTFS=$BASE/rootfs
PROFILE=/mnt/profile/braillescale/samba
RUN=/run/braillescale/samba
CFG=$PROFILE/smb.conf
child=
locked=no

fail() { echo "braillescale Samba: $*" >&2; exit 1; }
bs_stat() { "$APP/bin/bs-stat" "$@"; }
canonical_dir() {
    test -d "$1" && test "$(readlink -f "$1")" = "$1" || fail "unsafe directory: $1"
}
valid_hostname() {
    # Preserve the actual name for getaddrinfo; reject unsafe names rather than
    # stripping characters and silently mapping a different hostname.
    printf '%s\n' "$1" | LC_ALL=C awk '
        NR != 1 || length($0) < 1 || length($0) > 253 {bad=1}
        {
            n=split($0, labels, ".")
            for (i=1; i<=n; i++) {
                if (length(labels[i]) > 63 || labels[i] !~ /^[A-Za-z0-9]([A-Za-z0-9-]*[A-Za-z0-9])?$/) bad=1
            }
        }
        END {exit bad || NR != 1}'
}
prepare_hosts() {
    kernel_hostname=$(uname -n) || fail 'cannot read kernel hostname'
    valid_hostname "$kernel_hostname" || fail 'unsafe kernel hostname'
    canonical_dir "$ROOTFS/etc"
    test ! -L "$ROOTFS/etc/hosts" || fail 'unsafe private hosts file'
    hosts_temporary=$(mktemp "$ROOTFS/etc/.hosts.XXXXXX") || fail 'cannot stage private hosts'
    if printf '127.0.0.1 localhost braillescale %s\n' "$kernel_hostname" > "$hosts_temporary" &&
        chmod 644 "$hosts_temporary" && mv -f "$hosts_temporary" "$ROOTFS/etc/hosts"; then
        :
    else
        rm -f "$hosts_temporary"
        fail 'cannot replace private hosts file'
    fi
}
mounted() { awk -v wanted="$1" '$2 == wanted { found=1 } END { exit !found }' /proc/mounts; }
bind_targets() {
    printf '%s\n' /share/sd /share/usb /share/internal /dev/random /dev/urandom /dev/null "$RUN" "$PROFILE"
}
latch_failure() {
    # Keep this outside launch.lock so a partial lock removal cannot erase it.
    : > "$RUN/cleanup.failed"
    echo 'braillescale Samba: cleanup incomplete; explicit successful stopcleanup required' >&2
}
assert_clean() {
    test ! -e "$RUN/cleanup.failed" || fail 'previous cleanup failed; run stopcleanup'
    test ! -e "$RUN/launch.lock" || fail 'backend lock exists; run stopcleanup'
    for target in $(bind_targets); do
        if mounted "$ROOTFS$target"; then
            latch_failure
            fail 'unexplained existing private bind; run stopcleanup'
        fi
    done
}
bind_mount() {
    source=$1
    destination=$2
    # Never reuse a previous mount, even when its current inode seems to match.
    mounted "$destination" && fail 'existing private bind refused'
    identity=$(bs_stat -c '%d:%i' "$source") || fail 'cannot inspect bind source'
    mount -o bind "$source" "$destination"
    mounted "$destination" || fail 'bind did not appear in mount table'
    test "$(bs_stat -c '%d:%i' "$source")" = "$identity" &&
        test "$(bs_stat -c '%d:%i' "$destination")" = "$identity" || fail 'bind source changed or identity mismatched'
    printf '%s %s %s\n' "$source" "$destination" "$identity" >> "$RUN/launch.lock/binds"
}
verify_binds() {
    while read -r source destination identity; do
        mounted "$destination" &&
            test "$(bs_stat -c '%d:%i' "$source")" = "$identity" &&
            test "$(bs_stat -c '%d:%i' "$destination")" = "$identity" || fail 'bind identity changed before backend execution'
    done < "$RUN/launch.lock/binds"
}
bind_dir() {
    canonical_dir "$1"
    canonical_dir "$ROOTFS$2"
    bind_mount "$1" "$ROOTFS$2"
}
owned_pids() {
    for proc in /proc/[0-9]*; do
        # Cortex-A5 fork/exec is costly: inspect comm with the shell builtin
        # before spawning readlink, but keep both ownership checks below.
        IFS= read -r process_name 2>/dev/null < "$proc/comm" || continue
        case "$process_name" in smbd*|samba-dcerpcd*|rpcd_*) ;; *) continue ;; esac
        test "$(readlink "$proc/root" 2>/dev/null || :)" = "$ROOTFS" || continue
        case "$(readlink "$proc/exe" 2>/dev/null || :)" in
            "$ROOTFS"/usr/sbin/smbd|"$ROOTFS"/usr/lib/samba/samba-dcerpcd|"$ROOTFS"/usr/lib/samba/rpcd_*)
                echo "${proc##*/}" ;;
        esac
    done
}
kill_owned() {
    # Verify the private chroot for every PID; never signal vendor services.
    for pid in $(owned_pids); do kill -TERM "$pid" 2>/dev/null || :; done
    n=0
    while test -n "$(owned_pids)" && test "$n" -lt 5; do sleep 1; n=$((n+1)); done
    for pid in $(owned_pids); do kill -KILL "$pid" 2>/dev/null || :; done
    n=0
    while test -n "$(owned_pids)" && test "$n" -lt 2; do sleep 1; n=$((n+1)); done
    test -z "$(owned_pids)"
}
launcher_active() {
    test -f "$RUN/launch.lock/owner.pid" || return 1
    owner=$(cat "$RUN/launch.lock/owner.pid")
    case "$owner" in ''|*[!0-9]*) return 1 ;; esac
    test "$owner" != "$$" || return 1
    # A zombie has finished its EXIT cleanup even if its controller has not
    # reaped it yet. No signal is sent using this PID file.
    test -r "/proc/$owner/stat" && awk '$3 != "Z" {live=1} END {exit !live}' "/proc/$owner/stat"
}
wait_launcher() {
    n=0
    while launcher_active && test "$n" -lt 3; do sleep 1; n=$((n+1)); done
    if launcher_active; then latch_failure; return 1; fi
}
cleanup() {
    failed=no
    if test "$locked" = yes && test -f "$RUN/launch.lock/owner.pid"; then
        test "$(cat "$RUN/launch.lock/owner.pid")" = "$$" || { latch_failure; return 1; }
    fi
    if test -n "$(owned_pids)"; then
        latch_failure
        return 1
    fi
    for target in $(bind_targets); do
        if mounted "$ROOTFS$target"; then
            umount "$ROOTFS$target" || failed=yes
        fi
    done
    # Also catch stacked mounts and umount implementations that report success
    # while a target remains mounted. No lock/latch is released in that state.
    for target in $(bind_targets); do
        mounted "$ROOTFS$target" && failed=yes
    done
    if test "$failed" = yes; then latch_failure; return 1; fi
    if test -d "$RUN/launch.lock"; then
        rm -f "$RUN/launch.lock/binds" "$RUN/launch.lock/owner.pid"
        rmdir "$RUN/launch.lock" || { latch_failure; return 1; }
    fi
    rm -f "$RUN/cleanup.failed"
}
finish() {
    result=$?
    trap - EXIT
    if cleanup; then exit "$result"; else exit 1; fi
}
prepare() {
    canonical_dir "$ROOTFS"
    mkdir -p "$PROFILE" "$RUN"
    canonical_dir "$PROFILE"
    canonical_dir "$RUN"
    chmod 700 "$PROFILE" "$RUN"
    assert_clean
    mkdir "$RUN/launch.lock" || fail 'backend already starting/running'
    locked=yes
    printf '%s\n' "$$" > "$RUN/launch.lock/owner.pid"
    : > "$RUN/launch.lock/binds"
    trap 'finish' EXIT
    prepare_hosts
    test -f "$CFG" && test ! -L "$CFG" || fail 'missing private configuration'
    test "$(bs_stat -c %u "$CFG")" = 0 || fail 'configuration must belong to root'
    test "$(bs_stat -c %a "$CFG")" = 600 || fail 'configuration must have mode 600'
    mkdir -p "$PROFILE/private" "$PROFILE/state" "$RUN/cache" "$RUN/lock" "$RUN/ncalrpc"
    bind_dir "$PROFILE" "$PROFILE"
    bind_dir "$RUN" "$RUN"
    for node in null urandom random; do
        test ! -L "$ROOTFS/dev/$node" || fail 'unsafe device placeholder'
        test -e "$ROOTFS/dev/$node" || : > "$ROOTFS/dev/$node"
        bind_mount "/dev/$node" "$ROOTFS/dev/$node"
    done
}
share_enabled() {
    awk -v wanted="$1" '
        /^[ \t]*\[/ {
            section=$0
            sub(/^[ \t]*\[[ \t]*/,"",section)
            sub(/[ \t\r]*\][ \t\r]*$/,"",section)
        }
        section == wanted && /^[ \t]*path[ \t]*=/ {
            path=$0; sub(/^[^=]*=[ \t]*/,"",path); sub(/[ \t\r]*$/,"",path)
            if (path == "/share/" wanted) found=1; else bad=1
        }
        END { exit !(found && !bad) }' "$CFG"
}
validate_sections() {
    awk '/^[ \t]*\[/ {s=$0; sub(/^[ \t]*\[[ \t]*/,"",s); sub(/[ \t\r]*\][ \t\r]*$/,"",s); if(s!="global" && s!="internal" && s!="usb" && s!="sd") exit 1}' "$CFG" || fail 'unsupported share section'
    share_enabled internal || fail 'internal share must use /share/internal'
    for name in usb sd; do
        if awk -v wanted="$name" '/^[ \t]*\[/ {s=$0; sub(/^[ \t]*\[[ \t]*/,"",s); sub(/[ \t\r]*\][ \t\r]*$/,"",s); if(s==wanted) found=1} END {exit !found}' "$CFG"; then
            share_enabled "$name" || fail "$name share has an invalid path"
        fi
    done
}
test "$(id -u)" = 0 || fail 'root controller required'
case "${1-}" in
    start|startforeground)
        test -z "$(owned_pids)" || fail 'backend already running'
        prepare
        validate_sections
        bind_dir /mnt/user/userdata /share/internal
        for name in usb sd; do
            if share_enabled "$name"; then
                mounted "/mnt/$name" || fail "$name is not mounted"
                bind_dir "/mnt/$name" "/share/$name"
            fi
        done
        verify_binds
        chroot "$ROOTFS" /usr/bin/testparm -s "$CFG" >/dev/null 2>&1 || fail 'invalid configuration'
        verify_binds
        trap 'kill_owned || :; if test -n "$child"; then wait "$child" 2>/dev/null || :; fi; exit 0' INT TERM HUP
        chroot "$ROOTFS" /usr/sbin/smbd -F --no-process-group -s "$CFG" \
            '--option=interfaces=127.0.0.1' '--option=bind interfaces only=yes' \
            '--option=smb ports=1445' '--option=disable netbios=yes' &
        child=$!
        result=0
        wait "$child" || result=$?
        kill_owned
        exit "$result"
        ;;
    stop|stopcleanup)
        canonical_dir "$ROOTFS"
        mkdir -p "$RUN"
        canonical_dir "$RUN"
        kill_owned || { latch_failure; exit 1; }
        # Let the foreground wrapper finish its own EXIT trap before a later
        # start can acquire the lock and establish a new generation of binds.
        wait_launcher
        cleanup
        ;;
    password|passwordstdin)
        test -z "$(owned_pids)" || fail 'stop sharing before changing its password'
        prepare
        verify_binds
        # smbpasswd reads two password lines from inherited stdin; never argv/env.
        chroot "$ROOTFS" /usr/bin/smbpasswd -s -c "$CFG" -a braillescale >/dev/null
        ;;
    reload)
        # Restart, rather than reload, for write-policy/media revocation.
        test -n "$(owned_pids)" || fail 'backend not running'
        chroot "$ROOTFS" /usr/bin/smbcontrol -s "$CFG" smbd reload-config
        ;;
    *) fail 'usage: launch.sh startforeground|stopcleanup|passwordstdin|reload' ;;
esac
