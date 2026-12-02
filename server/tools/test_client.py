"""Test client for the Haki game server.

Connects as one player, sends a scripted movement sequence at 60 Hz and prints the server's
authoritative snapshots (protocol: packet.go).

    python3 tools/test_client.py --session 1001 --player 1 --token 9876543210123456
    python3 tools/test_client.py ... --script "east:2,stop:0.5,walk-east:1,north:2"

Script steps are direction[:seconds]; directions are world axes (engine X/Z): east = +X,
west = -X, north = -Z, south = +Z, stop. Prefix "walk-" holds the Walk button.
"""
import argparse
import socket
import struct
import time

MAGIC = 0x47414D45

PKT_CONNECT_REQUEST = 1
PKT_CONNECT_ACCEPT = 2
PKT_PLAYER_INPUT = 3
PKT_WORLD_SNAPSHOT = 4
PKT_HEARTBEAT = 5

BUTTON_WALK = 1 << 1
FLAG_GROUNDED = 1 << 0
FLAG_IN_GRASS = 1 << 1

# Little-endian, no padding.
HEADER_FMT = "<IBQI"  # 17 bytes: magic(u32), type(u8), sessionId(u64), seq(u32)
HEADER_SIZE = struct.calcsize(HEADER_FMT)
CONNECT_REQ_FMT = HEADER_FMT + "IQ"  # + playerId(u32), joinToken(u64)
INPUT_PKT_FMT = HEADER_FMT + "IHfff"  # + inputTick(u32), buttons(u16), moveX(f32), moveZ(f32), yaw(f32)
# Snapshot v2 player: id, pos xyz, vel xz, yaw, flags, lastInputSeq (33 bytes)
PLAYER_SNAP_FMT = "<IffffffBI"
PLAYER_SNAP_SIZE = struct.calcsize(PLAYER_SNAP_FMT)

DIRECTIONS = {"east": (1, 0), "west": (-1, 0), "north": (0, -1), "south": (0, 1), "stop": (0, 0)}


def decode(data):
    """Returns ("accept", accepted, tick_rate) or ("snapshot", tick, [players]) or None."""
    if len(data) < HEADER_SIZE:
        return None
    magic, pkt_type, session_id, seq = struct.unpack_from(HEADER_FMT, data, 0)
    if magic != MAGIC:
        return None
    if pkt_type == PKT_CONNECT_ACCEPT:
        accepted, tick_rate = struct.unpack_from("<BB", data, HEADER_SIZE)
        return ("accept", bool(accepted), tick_rate)
    if pkt_type == PKT_WORLD_SNAPSHOT:
        tick, count = struct.unpack_from("<IB", data, HEADER_SIZE)
        offset = HEADER_SIZE + 5
        players = []
        for _ in range(count):
            if offset + PLAYER_SNAP_SIZE > len(data):
                break
            pid, x, y, z, vx, vz, yaw, flags, ack = struct.unpack_from(PLAYER_SNAP_FMT, data, offset)
            players.append(dict(id=pid, pos=(x, y, z), vel=(vx, vz), yaw=yaw, flags=flags, ack=ack))
            offset += PLAYER_SNAP_SIZE
        return ("snapshot", tick, players)
    return None


def describe(p):
    flags = []
    if p["flags"] & FLAG_GROUNDED:
        flags.append("grounded")
    if p["flags"] & FLAG_IN_GRASS:
        flags.append("GRASS")
    x, y, z = p["pos"]
    return (f"player {p['id']}: pos=({x:6.2f}, {y:5.2f}, {z:6.2f}) "
            f"speed={(p['vel'][0] ** 2 + p['vel'][1] ** 2) ** 0.5:4.2f} yaw={p['yaw']:5.2f} "
            f"ack={p['ack']} {' '.join(flags)}")


def parse_script(text):
    steps = []
    for item in text.split(","):
        name, _, seconds = item.strip().partition(":")
        walk = name.startswith("walk-")
        name = name[5:] if walk else name
        if name not in DIRECTIONS:
            raise SystemExit(f"unknown direction {name!r}")
        steps.append((name, walk, float(seconds or 1)))
    return steps


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--host", default="127.0.0.1")
    parser.add_argument("--port", type=int, default=9000)
    parser.add_argument("--session", type=int, default=1001)
    parser.add_argument("--player", type=int, default=1)
    parser.add_argument("--token", type=int, default=9876543210123456)
    parser.add_argument("--script", default="east:2,stop:0.5,walk-east:1,north:2,stop:0.5")
    parser.add_argument("--print-every", type=float, default=0.25, help="seconds between printed snapshots")
    args = parser.parse_args()

    server = (args.host, args.port)
    sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    sock.settimeout(2.0)

    sock.sendto(struct.pack(CONNECT_REQ_FMT, MAGIC, PKT_CONNECT_REQUEST, args.session, 1, args.player, args.token), server)
    while True:
        try:
            data, _ = sock.recvfrom(1400)
        except socket.timeout:
            raise SystemExit("no ConnectAccept (wrong session/player/token, or server not running)")
        msg = decode(data)
        if msg and msg[0] == "accept":
            print(f"[ConnectAccept] accepted={msg[1]} tickRate={msg[2]}Hz")
            break

    sock.setblocking(False)
    seq = 1
    latest = None
    for name, walk, seconds in parse_script(args.script):
        dx, dz = DIRECTIONS[name]
        buttons = BUTTON_WALK if walk else 0
        print(f"--- {'walk ' if walk else ''}{name} for {seconds}s")
        end = time.monotonic() + seconds
        next_print = 0.0
        while time.monotonic() < end:
            seq += 1
            sock.sendto(struct.pack(INPUT_PKT_FMT, MAGIC, PKT_PLAYER_INPUT, args.session, seq, seq, buttons,
                                    float(dx), float(dz), 0.0), server)
            try:
                while True:
                    data, _ = sock.recvfrom(1400)
                    msg = decode(data)
                    if msg and msg[0] == "snapshot":
                        latest = msg
            except BlockingIOError:
                pass
            now = time.monotonic()
            if latest and now >= next_print:
                for p in latest[2]:
                    print(f"  tick {latest[1]:5d} {describe(p)}")
                next_print = now + args.print_every
            time.sleep(1 / 60)
    if latest:
        print("--- final")
        for p in latest[2]:
            print(f"  tick {latest[1]:5d} {describe(p)}")


if __name__ == "__main__":
    main()
