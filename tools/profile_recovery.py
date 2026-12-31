"""Export qxray profile snapshots without changing the source. Python 3.10+."""

import argparse
import base64
import json
import os
from pathlib import Path
import re
import stat
import sys
import unicodedata


INDEXES = ("connections.json", "groups.json", "routes.json")
SUFFIX = ".qxray.json"
UNDO = re.compile(r"undo-([0-9]{1,19})-[0-9a-f]{8}(?:-[0-9a-f]{4}){3}-[0-9a-f]{12}\.json")


class RecoveryError(Exception):
    """Only fixed, non-sensitive messages are suitable for display."""


def require(condition, message="Invalid profile or recovery data."):
    if not condition:
        raise RecoveryError(message)


def safe_id(value):
    return (value not in ("", ".", "..") and not re.search(r'[\\/:*?"<>|\x00-\x1f\ud800-\udfff]', value)
            and not re.fullmatch(r"(?:con|prn|aux|nul|com[1-9¹²³]|lpt[1-9¹²³])", value.split(".")[0].rstrip(), re.I))


def allowed(key):
    return key in INDEXES or (key.startswith("connections/") and key.endswith(SUFFIX)
                              and safe_id(key[len("connections/"):-len(SUFFIX)]))


def checked_stat(path, directory=False):
    info = path.lstat()
    require(not (getattr(info, "st_file_attributes", 0) & stat.FILE_ATTRIBUTE_REPARSE_POINT),
            "Reparse points are not supported.")
    if directory:
        require(stat.S_ISDIR(info.st_mode), "Expected an ordinary directory without links.")
    else:
        require(stat.S_ISREG(info.st_mode) and info.st_nlink == 1, "Expected an ordinary unlinked file.")
    return info


def directory_path(path):
    require(".." not in path.parts, "Use a directory path without parent traversal.")
    path = path.absolute()
    for parent in reversed(path.parents):
        checked_stat(parent, directory=True)
    checked_stat(path, directory=True)
    return path


def read_file(path):
    before = checked_stat(path)
    flags = os.O_RDONLY | getattr(os, "O_BINARY", 0) | getattr(os, "O_NOFOLLOW", 0)
    with os.fdopen(os.open(path, flags), "rb") as stream:
        require(os.path.samestat(before, os.fstat(stream.fileno())), "Source changed. Close qxray and retry.")
        return stream.read()


def json_object(data):
    def unique(pairs):
        result = dict(pairs)
        require(len(result) == len(pairs))
        return result

    def invalid_constant(_):
        raise RecoveryError("Invalid JSON number.")

    try:
        obj = json.loads(data.decode("utf-8-sig"), object_pairs_hook=unique, parse_constant=invalid_constant)
    except (ValueError, RecursionError):
        raise RecoveryError("Invalid JSON.") from None
    require(isinstance(obj, dict))
    return obj


def rollback(files, path):
    # Each record only contains the previous bytes of files changed in one
    # transaction. Null means the file did not exist before that transaction.
    journal = json_object(read_file(path))
    require(journal, "Empty recovery record.")
    for key, value in journal.items():
        require(allowed(key), "Unexpected path in recovery record.")
        if value is None:
            files.pop(key, None)
        else:
            require(isinstance(value, str))
            try:
                files[key] = base64.b64decode(value, validate=True)
            except ValueError:
                raise RecoveryError("Invalid recovery record encoding.") from None


def entries(folder):
    try:
        checked_stat(folder, directory=True)
    except FileNotFoundError:
        return []
    return list(folder.iterdir())


def snapshots(source):
    """Yield successive in-memory states. Consumers must use each before advancing."""
    files = {}
    for name in INDEXES:
        try:
            files[name] = read_file(source / name)
        except FileNotFoundError:
            pass
    for item in entries(source / "connections"):
        if item.name.endswith(SUFFIX):
            key = "connections/" + item.name
            require(allowed(key))
            files[key] = read_file(item)

    history = []
    pending = None
    for item in entries(source / "backups"):
        if item.name == "pending.json":
            pending = item
        elif item.name.startswith("undo-") and item.name.endswith(".json"):
            match = UNDO.fullmatch(item.name)
            require(match, "Unrecognized undo filename. Cannot order recovery records.")
            history.append((int(match[1]), checked_stat(item).st_mtime_ns, item))
    require(files or pending or history, "No profile data found.")
    if pending:
        rollback(files, pending)
    yield "current", files

    # UUIDs are random, never a chronological tie-breaker. Refuse to guess
    # when two commits also share the filesystem modification timestamp.
    history.sort(key=lambda entry: entry[:2], reverse=True)
    for i, (timestamp, modified, item) in enumerate(history):
        if i + 1 < len(history):
            require((timestamp, modified) != history[i + 1][:2], "Ambiguous undo order. Recovery stopped.")
        rollback(files, item)
        yield item.name, files


def validate(files):
    # Validate after rollback. The very reason for recovery may be a corrupt
    # current index, or an intermediate state that references a missing node.
    require(len({unicodedata.normalize("NFC", key).casefold() for key in files}) == len(files),
            "Conflicting filenames in snapshot.")
    objects = {}
    for key, data in files.items():
        require(allowed(key))
        obj = json_object(data)
        if key in INDEXES:
            require(all(safe_id(name) and isinstance(entry, dict) for name, entry in obj.items()))
            objects[key] = obj
    require(("connections.json" in objects) == ("groups.json" in objects))
    require("connections.json" in objects or len(files) == len(objects))
    nodes = objects.get("connections.json", {})
    for group in objects.get("groups.json", {}).values():
        ids = group.get("connections", [])
        require(isinstance(ids, list) and all(isinstance(node, str) and node in nodes for node in ids))
    require(all(f"connections/{node}{SUFFIX}" in files for node in nodes), "Snapshot is missing node files.")
    return len(nodes)


def export(source, destination, files):
    parent = directory_path(destination.parent)
    require(safe_id(destination.name) and not destination.name.endswith((" ", ".")), "Invalid destination name.")
    require(all(not source.samefile(part) for part in (parent, *parent.parents)),
            "Choose a destination outside the source.")
    output = parent / destination.name
    # Exclusive creation also rejects empty directories and dangling links.
    output.mkdir(mode=0o700, exist_ok=False)
    (output / "connections").mkdir(mode=0o700)
    for key in sorted(files, key=lambda name: name in INDEXES):
        target = output / key
        checked_stat(target.parent, directory=True)
        flags = os.O_WRONLY | os.O_CREAT | os.O_EXCL | getattr(os, "O_BINARY", 0) | getattr(os, "O_NOFOLLOW", 0)
        with os.fdopen(os.open(target, flags, 0o600), "wb") as stream:
            stream.write(files[key])


def main(argv=None):
    parser = argparse.ArgumentParser(
        description="Close qxray first. Export nodes, groups and routes to a new directory. Never edits the source.",
        epilog="current rolls back pending.json in memory. Each undo filename selects the state BEFORE that commit.",
    )
    commands = parser.add_subparsers(dest="command", required=True)
    listing = commands.add_parser("list", help="List snapshots newest first, without printing profile contents.")
    restore = commands.add_parser("restore", help="Export a verified snapshot to a new, independent directory.")
    for command in (listing, restore):
        command.add_argument("source", type=Path, help="Profile directory containing the indexes and backups/.")
    restore.add_argument("point", help="current or an exact undo filename returned by list.")
    restore.add_argument("destination", type=Path, help="New directory outside the source. Its parent must exist.")
    args = parser.parse_args(argv)
    try:
        source = directory_path(args.source)
        available = False
        for name, files in snapshots(source):
            if args.command == "restore" and args.point != name:
                continue
            try:
                count = validate(files)
            except RecoveryError:
                if args.command == "restore":
                    raise
                print(name, "unavailable")
                continue
            if args.command == "restore":
                export(source, args.destination, files)
                print("Restored", count, "indexed profiles.")
                return 0
            print(name, "available", count)
            available = True
        require(args.command == "list", "Unknown recovery point. Choose an exact name from list.")
        require(available, "No complete snapshot found.")
        return 0
    except RecoveryError as error:
        print(error, file=sys.stderr)
    except FileExistsError:
        print("Destination exists. Choose a new directory.", file=sys.stderr)
    except (OSError, ValueError):
        print("File access failed. Do not use an incomplete export. Retry with a new directory.", file=sys.stderr)
    return 1


if __name__ == "__main__":
    sys.exit(main())
