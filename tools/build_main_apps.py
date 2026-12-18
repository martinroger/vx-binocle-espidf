#!/usr/bin/env python3
"""
Automated Main Cluster Applications Builder (VX Binocle)
=========================================================
Builds the primary firmware applications for the VX Binocle instrument cluster:
  - Interface Board (ITF)       ==> interface_board_<hw>.bin, one per hardware revision
  - Left Display Board (LDB)     ==> left_screen.bin
  - Right Display Board (RDB)    ==> right_screen.bin

The interface board is built once per hardware revision (prev03, v03, v04 by default, see --hw), each in
build/<hw> with its own sdkconfig and the sdkconfig.defaults.<hw> profile, like CI and the CMake presets.

Strictly pins to ESP-IDF v5.5.5 when running via eim.
Supports interactive step-by-step guidance when invoked without arguments.

Usage:
    python tools/build_main_apps.py [--app {itf,ldb,left,rdb,right,all}] [--hw {all|prev03,v03,v04}] [--output-dir DIR] [--clean] [--flash-bundle]
"""

import argparse
import hashlib
import shlex
import shutil
import subprocess
import sys
from pathlib import Path
from typing import Optional

from hw_revisions import HW_REVISIONS, hw_build_dir, hw_idf_args, resolve_hw_revisions

# Workspace Root
REPO_ROOT = Path(__file__).resolve().parent.parent

# Pinned ESP-IDF Framework Version
TARGET_IDF_VERSION = "v5.5.5"

# Main target configurations
TARGET_CONFIGS = {
    "itf": {
        "name": "ITF",
        "display_name": "Interface Board",
        "project_dir": REPO_ROOT / "interface_board",
        "app_bin": "interface_board.bin",
        "aliases": ["itf", "interface_board"],
        "hw_revisions": True,  # built once per interface board hardware revision
    },
    "left": {
        "name": "LDB",
        "display_name": "Left Display Board",
        "project_dir": REPO_ROOT / "left_screen",
        "app_bin": "left_screen.bin",
        "aliases": ["left", "ldb", "left_screen"],
    },
    "right": {
        "name": "RDB",
        "display_name": "Right Display Board",
        "project_dir": REPO_ROOT / "right_screen",
        "app_bin": "right_screen.bin",
        "aliases": ["right", "rdb", "right_screen"],
    },
}


def calculate_md5(file_path: Path) -> str:
    """Calculate MD5 checksum of a file."""
    hasher = hashlib.md5()
    with open(file_path, "rb") as f:
        for chunk in iter(lambda: f.read(65536), b""):
            hasher.update(chunk)
    return hasher.hexdigest()


def human_size(num_bytes: int) -> str:
    """Format bytes into a human readable string."""
    for unit in ["B", "KB", "MB", "GB"]:
        if num_bytes < 1024.0:
            return f"{num_bytes:.1f} {unit}"
        num_bytes /= 1024.0
    return f"{num_bytes:.1f} TB"


def detect_build_runner() -> list[str]:
    """Detect whether to use eim or idf.py."""
    if shutil.which("eim"):
        return ["eim", "run"]
    if shutil.which("idf.py"):
        return ["idf.py"]
    return ["idf.py"]


def run_command(cmd: list[str], cwd: Path, description: str) -> None:
    """Run a shell command with proper error reporting."""
    print(f"\n[EXEC] {description}")
    print(f"       Directory: {cwd}")
    print(f"       Command:   {' '.join(cmd)}")

    res = subprocess.run(cmd, cwd=cwd)
    if res.returncode != 0:
        print(f"\n[ERROR] Command failed with exit code {res.returncode}: {' '.join(cmd)}", file=sys.stderr)
        sys.exit(res.returncode)


def build_main_project(
    target_key: str,
    runner: list[str],
    output_dir: Path,
    clean: bool = False,
    flash_bundle: bool = False,
    hw_rev: Optional[str] = None,
) -> tuple[Path, str, str]:
    """Build a main application project and copy output binary (or full bundle) to output_dir.

    With hw_rev, the project builds in build/<hw_rev> with its own sdkconfig and the sdkconfig.defaults.<hw_rev>
    profile, and the outputs carry the revision in their name (interface_board_v04.bin, itf_v04_bundle/).
    """
    cfg = TARGET_CONFIGS[target_key]
    proj_dir = cfg["project_dir"]
    build_dir = hw_build_dir(proj_dir, hw_rev) if hw_rev else proj_dir / "build"
    idf_args = hw_idf_args(proj_dir, hw_rev) if hw_rev else []
    rev_label = f" HW {HW_REVISIONS[hw_rev]}" if hw_rev else ""

    print("\n" + "=" * 60)
    print(f"  Building Main App: {cfg['display_name']} ({cfg['name']}){rev_label} [IDF: {TARGET_IDF_VERSION}]")
    print("=" * 60)

    if clean:
        if build_dir.exists():
            print(f"[CLEAN] Removing {build_dir}")
            shutil.rmtree(build_dir, ignore_errors=True)
        # Per-revision builds keep their sdkconfig inside build/<hw_rev>, removed above
        sdkconfig_path = proj_dir / "sdkconfig"
        if not hw_rev and sdkconfig_path.exists():
            print(f"[CLEAN] Removing {sdkconfig_path}")
            sdkconfig_path.unlink()

    if runner[0] == "eim":
        # Strictly pin to TARGET_IDF_VERSION to prevent context leakage; eim runs the string through a shell
        cmd = ["eim", "run", shlex.join(["idf.py", *idf_args, "build"]), TARGET_IDF_VERSION]
    else:
        cmd = ["idf.py", *idf_args, "build"]

    run_command(cmd, cwd=proj_dir, description=f"Building {cfg['display_name']}{rev_label}")

    app_bin_path = build_dir / cfg["app_bin"]
    if not app_bin_path.exists():
        print(f"[ERROR] Expected app binary not found: {app_bin_path}", file=sys.stderr)
        sys.exit(1)

    out_name = cfg["app_bin"]
    if hw_rev:
        out_name = f"{Path(out_name).stem}_{hw_rev}{Path(out_name).suffix}"
    dest_app_bin = output_dir / out_name
    shutil.copy2(app_bin_path, dest_app_bin)

    if flash_bundle:
        bundle_name = f"{cfg['name'].lower()}_{hw_rev}_bundle" if hw_rev else f"{cfg['name'].lower()}_bundle"
        bundle_dir = output_dir / bundle_name
        bundle_dir.mkdir(parents=True, exist_ok=True)
        shutil.copy2(app_bin_path, bundle_dir / cfg["app_bin"])

        bootloader_bin = build_dir / "bootloader" / "bootloader.bin"
        partition_bin = build_dir / "partition_table" / "partition-table.bin"
        flasher_args = build_dir / "flasher_args.json"

        if bootloader_bin.exists():
            shutil.copy2(bootloader_bin, bundle_dir / "bootloader.bin")
        if partition_bin.exists():
            shutil.copy2(partition_bin, bundle_dir / "partition-table.bin")
        if flasher_args.exists():
            shutil.copy2(flasher_args, bundle_dir / "flasher_args.json")

        print(f"[BUNDLE] Exported full flashing bundle to: {bundle_dir}")

    md5_hash = calculate_md5(dest_app_bin)
    size_str = human_size(dest_app_bin.stat().st_size)

    return dest_app_bin, size_str, md5_hash


def resolve_target(app_arg: str) -> list[str]:
    """Resolve CLI target argument to list of target keys."""
    app_lower = app_arg.lower()
    if app_lower == "all":
        return ["itf", "left", "right"]

    for key, cfg in TARGET_CONFIGS.items():
        if app_lower == key or app_lower in cfg["aliases"]:
            return [key]

    valid = ["all"] + [alias for cfg in TARGET_CONFIGS.values() for alias in cfg["aliases"]]
    print(f"[ERROR] Unknown application '{app_arg}'. Valid choices: {', '.join(valid)}", file=sys.stderr)
    sys.exit(1)


def interactive_wizard() -> tuple[list[str], list[str], bool, bool, Path]:
    """Interactively guide the user to select what to build and how."""
    print("=" * 65)
    print("  🚀 VX Binocle Main Apps Builder — Interactive Wizard")
    print(f"  Target Framework: ESP-IDF {TARGET_IDF_VERSION}")
    print("=" * 65)
    print("\nSelect applications to build:")
    print("  [1] All 3 cluster apps (Interface Board, Left Display, Right Display)")
    print("  [2] Interface Board only (ITF)")
    print("  [3] Left Display Board only (LDB)")
    print("  [4] Right Display Board only (RDB)")
    print("  [5] Custom multi-selection (step-by-step)")

    target_keys = ["itf", "left", "right"]
    choice = input("\nEnter choice [1-5] (default 1): ").strip()
    if choice == "2":
        target_keys = ["itf"]
    elif choice == "3":
        target_keys = ["left"]
    elif choice == "4":
        target_keys = ["right"]
    elif choice == "5":
        target_keys = []
        for key in ["itf", "left", "right"]:
            cfg = TARGET_CONFIGS[key]
            ans = input(f"  Build {cfg['display_name']} ({cfg['name']})? [y/N]: ").strip().lower()
            if ans in ["y", "yes"]:
                target_keys.append(key)
        if not target_keys:
            print("[INFO] No applications selected. Defaulting to all.")
            target_keys = ["itf", "left", "right"]
    else:
        target_keys = ["itf", "left", "right"]

    hw_revs = list(HW_REVISIONS)
    if "itf" in target_keys:
        print("\nInterface board hardware revisions:")
        print(f"  [1] All ({', '.join(HW_REVISIONS)})")
        keys = list(HW_REVISIONS)
        for i, key in enumerate(keys, start=2):
            print(f"  [{i}] {key} only ({HW_REVISIONS[key]})")
        hw_choice = input(f"Enter choice [1-{len(keys) + 1}] (default 1): ").strip()
        if hw_choice.isdigit() and 2 <= int(hw_choice) <= len(keys) + 1:
            hw_revs = [keys[int(hw_choice) - 2]]

    clean_ans = input("\nPerform clean build (purge build/ directory and root sdkconfig)? [y/N]: ").strip().lower()
    clean = clean_ans in ["y", "yes"]

    bundle_ans = input("Export full flashing bundle (bootloader, partition-table, args)? [y/N]: ").strip().lower()
    flash_bundle = bundle_ans in ["y", "yes"]

    out_ans = input(f"Output directory (default: dist/main_apps): ").strip()
    output_dir = Path(out_ans).resolve() if out_ans else (REPO_ROOT / "dist" / "main_apps")

    return target_keys, hw_revs, clean, flash_bundle, output_dir


def main():
    # If invoked with no CLI arguments, launch interactive wizard
    is_interactive_flow = len(sys.argv) == 1

    parser = argparse.ArgumentParser(
        description=f"""
================================================================================
  Automated Main Cluster Applications Builder (VX Binocle)
================================================================================
Builds the primary instrument cluster firmware applications:
  1. ITF   -> Interface Board       ==> interface_board_<hw>.bin (one per --hw revision)
  2. LDB   -> Left Display Board    ==> left_screen.bin
  3. RDB   -> Right Display Board   ==> right_screen.bin

Interface board hardware revisions: prev03 (pre-v0.3), v03 (v0.3), v04 (v0.4, FRAM).
Each builds in interface_board/build/<hw> with sdkconfig.defaults.<hw> on top of sdkconfig.defaults.

Strictly pins build execution to ESP-IDF {TARGET_IDF_VERSION}.
""",
        epilog="""
EXAMPLES:
  Build all 3 cluster main applications:
    python tools/build_main_apps.py --app all

  Build only the v0.4 interface board:
    python tools/build_main_apps.py --app itf --hw v04

  Build only the Left Display:
    python tools/build_main_apps.py --app left

  Perform clean build and export full flash bundles:
    python tools/build_main_apps.py --app all --clean --flash-bundle --output-dir dist/main_release
""",
        formatter_class=argparse.RawDescriptionHelpFormatter,
    )
    parser.add_argument(
        "--app",
        default="all",
        help=(
            "Target application to compile:\n"
            "  'itf' / 'interface_board': Interface Board\n"
            "  'left' / 'ldb' / 'left_screen': Left Display Board\n"
            "  'right' / 'rdb' / 'right_screen': Right Display Board\n"
            "  'all': All three applications sequentially (default)"
        ),
    )
    parser.add_argument(
        "--hw",
        default="all",
        help=(
            "Interface board hardware revision(s) to build, comma separated:\n"
            "  'prev03', 'v03', 'v04', or 'all' (default). Display boards ignore it."
        ),
    )
    parser.add_argument(
        "--output-dir",
        type=Path,
        default=REPO_ROOT / "dist" / "main_apps",
        help="Destination directory for binaries and checksums.md5 (default: dist/main_apps)",
    )
    parser.add_argument(
        "--clean",
        action="store_true",
        help="Perform clean build by deleting target build directory and root sdkconfig.",
    )
    parser.add_argument(
        "--flash-bundle",
        action="store_true",
        help="Export full flashing bundle (bootloader.bin, partition-table.bin, flasher_args.json) in addition to app.bin.",
    )

    runner = detect_build_runner()

    if is_interactive_flow:
        targets, hw_revs, clean, flash_bundle, output_dir = interactive_wizard()
    else:
        args = parser.parse_args()
        targets = resolve_target(args.app)
        try:
            hw_revs = resolve_hw_revisions(args.hw)
        except ValueError as e:
            parser.error(str(e))
        clean = args.clean
        flash_bundle = args.flash_bundle
        output_dir = args.output_dir.resolve()

    output_dir.mkdir(parents=True, exist_ok=True)

    print("\n" + "=" * 65)
    print("  VX Binocle Main Applications Build Tool")
    print("=" * 65)
    print(f"Runner:       {' '.join(runner)} (Pinned: {TARGET_IDF_VERSION})")
    print(f"Targets:      {', '.join([TARGET_CONFIGS[t]['name'] for t in targets])}")
    if "itf" in targets:
        print(f"ITF HW revs:  {', '.join(hw_revs)}")
    print(f"Output Dir:   {output_dir}")
    print(f"Clean Build:  {clean}")
    print(f"Flash Bundle: {flash_bundle}")
    print("=" * 65)

    generated_apps: list[tuple[str, Path, str, str]] = []

    for target_key in targets:
        cfg = TARGET_CONFIGS[target_key]
        for hw_rev in (hw_revs if cfg.get("hw_revisions") else [None]):
            dest_bin, size_str, md5_hash = build_main_project(
                target_key=target_key,
                runner=runner,
                output_dir=output_dir,
                clean=clean,
                flash_bundle=flash_bundle,
                hw_rev=hw_rev,
            )
            label = f"{cfg['name']} {hw_rev}" if hw_rev else cfg["name"]
            generated_apps.append((label, dest_bin, size_str, md5_hash))

    # Write MD5 checksum file
    checksum_file = output_dir / "checksums.md5"
    with open(checksum_file, "w") as f:
        for name, bin_path, size_str, md5_hash in generated_apps:
            f.write(f"{md5_hash}  {bin_path.name}\n")

    print("\n" + "=" * 65)
    print("  🎉 Main Applications Build Complete!")
    print("=" * 65)
    print(f"{'Target':<12} {'Filename':<28} {'Size':<12} {'MD5 Checksum'}")
    print("-" * 65)
    for name, bin_path, size_str, md5_hash in generated_apps:
        print(f"{name:<12} {bin_path.name:<28} {size_str:<12} {md5_hash}")
    print("-" * 65)
    print(f"Checksums saved to: {checksum_file}\n")


if __name__ == "__main__":
    main()
