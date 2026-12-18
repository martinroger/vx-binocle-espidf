"""
Interface board hardware revisions shared by the build scripts.

The revision is a Kconfig choice in common/hw_revision. Each ITF project (interface_board and the ITF factory app)
has one sdkconfig.defaults.<rev> profile per revision, applied on top of sdkconfig.defaults, the same way CI and the
CMake presets do it. Each revision builds in its own build/<rev> folder with its own sdkconfig, so revisions never
share a stale configuration.
"""

from pathlib import Path

# Profile suffix -> human readable name. Order = build order.
HW_REVISIONS = {
    "prev03": "pre-v0.3",
    "v03": "v0.3",
    "v04": "v0.4 (FRAM)",
}


def resolve_hw_revisions(arg: str) -> list[str]:
    """Turn 'all' or a comma separated list such as 'v03,v04' into revision keys. Raises ValueError on unknown keys."""
    if arg.strip().lower() == "all":
        return list(HW_REVISIONS)
    revs = [r.strip().lower() for r in arg.split(",") if r.strip()]
    unknown = [r for r in revs if r not in HW_REVISIONS]
    if unknown or not revs:
        raise ValueError(
            f"Unknown hardware revision(s): {', '.join(unknown) or arg!r}. "
            f"Valid: all, {', '.join(HW_REVISIONS)} (comma separated)"
        )
    # Keep the canonical order and drop duplicates
    return [r for r in HW_REVISIONS if r in revs]


def hw_build_dir(proj_dir: Path, rev: str) -> Path:
    """Build folder of one revision, e.g. interface_board/build/v04 (same folders as the CMake presets)."""
    return proj_dir / "build" / rev


def hw_idf_args(proj_dir: Path, rev: str) -> list[str]:
    """idf.py arguments that select the build folder, sdkconfig and defaults profile of one revision."""
    profile = proj_dir / f"sdkconfig.defaults.{rev}"
    if not profile.exists():
        raise FileNotFoundError(f"Missing hardware revision profile: {profile}")
    build_dir = hw_build_dir(proj_dir, rev)
    return [
        "-B",
        str(build_dir),
        f"-DSDKCONFIG={build_dir / 'sdkconfig'}",
        f"-DSDKCONFIG_DEFAULTS=sdkconfig.defaults;sdkconfig.defaults.{rev}",
    ]
