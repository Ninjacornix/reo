#!/usr/bin/env python3
"""Launch the local x86-64 Linux development build through Vulkan on X11."""

import argparse
import hashlib
import ipaddress
import json
import os
from pathlib import Path
import queue
import re
import secrets
import shutil
import string
import struct
import subprocess
import sys
import tempfile
import threading
import time
import urllib.parse
import urllib.request

ROOT = Path(__file__).resolve().parents[2]
# Record keys written by tools/linux/build.py and the ELF in each extracted disc.
GAMES = {
    "file1": (("executable", "data", "iso"), "SLUS_207.65"),
    "file2": (("file2Executable", "file2Data", "file2Iso"), "SLUS_209.84"),
}
# openSNAP registration rules, as launcher/OnlineOptions.cs checks them.
USERNAME = re.compile(r"(?!_)(?!.*__)(?!.*_$)[A-Za-z0-9_]{4,10}")


def server_address(text):
    try:
        address = ipaddress.IPv4Address(text.strip())
    except ValueError:
        raise argparse.ArgumentTypeError("use a numeric IPv4 address such as 192.168.1.20") from None
    if address.packed[0] == 0 or address.packed[0] >= 224:
        raise argparse.ArgumentTypeError("use a unicast IPv4 address")
    return str(address)


def player_name(text):
    if not USERNAME.fullmatch(text):
        raise argparse.ArgumentTypeError("use 4-10 letters, digits or underscores; underscores cannot "
                                         "start, end or repeat")
    return text


def saved_password(host, username):
    """The account password in Secret Service, under the entry launcher/shared/PlatformCredentials.cs uses."""
    identity = hashlib.sha256(f"{host}\n{username}".encode()).hexdigest().upper()
    attributes = ["application", "OutbreakRecomp", "identity", identity]
    found = subprocess.run(["secret-tool", "lookup", *attributes], capture_output=True, text=True, timeout=60)
    password = found.stdout.strip()
    if not password and found.returncode in (0, 1):
        alphabet = string.ascii_lowercase + string.digits
        password = "".join(secrets.choice(alphabet) for _ in range(15))
        subprocess.run(["secret-tool", "store", "--label=Outbreak network account", *attributes],
                       input=password, capture_output=True, text=True, timeout=60, check=True)
    if not re.fullmatch(r"[A-Za-z0-9]{15}", password):
        raise ValueError("could not read the saved credential; Linux needs a running Secret Service "
                         "and secret-tool")
    return password


class NoRedirect(urllib.request.HTTPRedirectHandler):
    def redirect_request(self, *args, **kwargs):
        return None


def register(host, port, username, password):
    """Create the account, or confirm the saved one, on the server's sign-up page."""
    body = urllib.parse.urlencode({"username": username, "password": password}).encode()
    request = urllib.request.Request(f"http://{host}:{port}/reweb/signup/create_id.html", body)
    opener = urllib.request.build_opener(urllib.request.ProxyHandler({}), NoRedirect())
    with opener.open(request, timeout=20) as response:
        html = response.read(65537).decode("utf-8", "replace")
    if len(html) <= 65536 and "<!--AM-USA-COMP-SIGNUP-->" in html and \
            f"<!--INPUT-IDS-->{username}<!--INPUT-IDE-->" in html:
        return
    if "Password mismatch for existing user." in html:
        raise ValueError("that username is already in use on this server; choose another")
    raise ValueError("the server did not confirm account registration")


class NetworkAccount:
    """Answer the game's automatic sign-in requests the way launcher/AutomaticAccount.cs does."""

    def __init__(self, host, port, username, folder):
        self.host, self.port, self.username = host, port, username
        self.status = folder / "status"
        self.attempt, self.password = 0, None
        self.requests = queue.Queue()
        # HTTP and the credential hand-off run here, so the game's stderr is never left unread.
        threading.Thread(target=self.work, daemon=True).start()

    def observe(self, line):
        found = re.match(rb"\[COOP-AUTO\] (account-request|password-ready) (\d+)\s*$", line)
        if found:
            self.requests.put((found[1].decode(), int(found[2])))

    def publish(self, value):
        temporary = self.status.with_name("status.tmp")
        temporary.write_text(value, encoding="ascii")
        temporary.replace(self.status)

    def work(self):
        while True:
            request, number = self.requests.get()
            try:
                if request == "account-request" and self.attempt < number <= 1000:
                    self.attempt, self.password = number, None
                    password = saved_password(self.host, self.username)
                    register(self.host, self.port, self.username, password)
                    self.password = password
                    self.publish(f"ready {number}")
                elif request == "password-ready" and number == self.attempt and self.password:
                    self.deliver(number)
            except (OSError, ValueError, subprocess.SubprocessError) as error:
                print(f"[play.py] Network account: {error}", file=sys.stderr, flush=True)
                self.publish(f"error {number}")

    def deliver(self, number):
        password, self.password = self.password, None
        applied = Path(f"{self.status}.applied")
        credential = Path(f"{self.status}.credential")
        temporary = Path(f"{self.status}.credential.tmp")
        applied.unlink(missing_ok=True)
        try:
            with os.fdopen(os.open(temporary, os.O_WRONLY | os.O_CREAT | os.O_EXCL, 0o600), "wb") as stream:
                stream.write(struct.pack("<III", 0x52454F41, number, 15) + password.encode("ascii") + b"\0")
            temporary.replace(credential)
            self.publish(f"input {number}")
            deadline = time.monotonic() + 20
            while time.monotonic() < deadline:
                if applied.is_file() and applied.read_text().strip() == str(number):
                    self.publish(f"typed {number}")
                    return
                time.sleep(0.025)
            raise TimeoutError("the game did not accept the credential input")
        finally:
            temporary.unlink(missing_ok=True)
            credential.unlink(missing_ok=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--build", type=Path, default=ROOT / "build-linux")
    parser.add_argument("--game", choices=("file1", "file2"), default="file1")
    parser.add_argument("--route", choices=("title", "main-menu", "scenario", "character", "gameplay",
                                            "network-auto"),
                        help="Optional development-only automatic controller route")
    online = parser.add_argument_group("network play", "Join an openSNAP server, as the launcher does")
    online.add_argument("--coop-host", type=server_address, help="Server IPv4 address")
    online.add_argument("--coop-username", type=player_name, help="Player name on that server")
    online.add_argument("--signup-port", type=int, default=10128, help="Server sign-up TCP port (default 10128)")
    online.add_argument("--coop-local-server", action="store_true",
                        help="The server runs on this PC; the game's own sockets use loopback")
    args = parser.parse_args()
    if not sys.platform.startswith("linux"):
        parser.error("This launcher requires Linux")
    if not os.environ.get("DISPLAY"):
        parser.error("The game window and its Vulkan swapchain use X11; run it in an X11 or Xwayland session")
    if (args.coop_host is None) != (args.coop_username is None):
        parser.error("Network play needs both --coop-host and --coop-username")
    if not 0 < args.signup_port < 65536:
        parser.error("--signup-port must be a TCP port number")
    record = json.loads((args.build.resolve() / "linux-build.json").read_text())
    keys, name = GAMES[args.game]
    if keys[0] not in record:
        parser.error(f"No {args.game} build recorded; run tools/linux/build.py --game {args.game}")
    executable, disc, iso = (Path(record[key]) for key in keys)
    for path in (executable, disc / name, iso):
        if not path.is_file():
            raise FileNotFoundError(path)
    home = Path(os.environ.get("XDG_DATA_HOME", str(Path.home() / ".local/share"))) / "OutbreakRecomp"
    home.mkdir(parents=True, exist_ok=True)
    card = home / "memory-cards/default/data"
    card.mkdir(parents=True, exist_ok=True)
    environment = dict(os.environ)
    defaults = {
        "REO_ISO": str(iso),
        "REO_MC0_ROOT": str(card), "REO_MC1_ROOT": ":none:",
        "REO_NATURAL": "1", "REO_TURBO": "1", "REO_GS_BACKEND": "parallel",
        "REO_GS_THREAD": "1", "REO_GS_GPU_PRESENT": "1", "REO_GS_DISPATCH_PACE": "2",
        "REO_GS_SPRITE_DEPTH_PARALLEL": "1", "REO_VIF1_GPU_RESIDENT": "0",
        "REO_VIF1_ASYNC": "1", "REO_INTERNAL_RESOLUTION": "1", "REO_DEBUG_PANEL": "0",
        "REO_POST_AA": "none", "REO_GPU_MOVIE": "0",
    }
    for key, value in defaults.items():
        environment.setdefault(key, value)
    if args.route:
        environment["REO_TEST_ROUTE"] = args.route
    # Saves and runtime output are outside the replaceable build directory.
    command = [str(executable), "--game", args.game, "--elf", str(disc / name), "--data", str(disc)]
    if not args.coop_host:
        return subprocess.call(command, cwd=home, env=environment)
    # Without a network profile on the card the game stops at "Select Network Configuration".
    # The launcher writes this marker (OnlineOptions.PrepareMemoryCard) and keeps an existing profile.
    profile = card / "BWNETCNF"
    try:
        profile.mkdir()
    except FileExistsError:
        if not any(profile.iterdir()):
            parser.error(f"{profile} is empty; remove that folder before network play")
    else:
        (profile / "BWNETDCNF").write_bytes(b"REO native host profile provider v1")
    folder = Path(tempfile.mkdtemp(prefix="reo-network-"))
    environment.update({
        "REO_COOP_HOST": args.coop_host, "REO_COOP_PLATFORM_AUTH": "native",
        "REO_COOP_USERNAME": args.coop_username, "REO_COOP_AUTO_ACCOUNT": "1", "REO_NETCODE": "auto",
        "REO_COOP_ACCOUNT_STATUS": str(folder / "status"),
    })
    if args.coop_local_server:
        environment["REO_COOP_LOCAL_SERVER"] = "1"
    account = NetworkAccount(args.coop_host, args.signup_port, args.coop_username, folder)
    try:
        # The game requests its account on stderr; every line still reaches the terminal.
        with subprocess.Popen(command, cwd=home, env=environment, stderr=subprocess.PIPE) as game:
            for line in game.stderr:
                sys.stderr.buffer.write(line)
                sys.stderr.buffer.flush()
                account.observe(line)
        return game.returncode
    finally:
        shutil.rmtree(folder, ignore_errors=True)


if __name__ == "__main__":
    raise SystemExit(main())
