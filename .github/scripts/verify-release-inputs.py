#!/usr/bin/env python3

import json
import re
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
MANIFEST_PATH = ROOT / ".github" / "release-dependencies.json"
WORKFLOW_DIR = ROOT / ".github" / "workflows"
ACTIONS_DIR = ROOT / ".github" / "actions"
WINDOWS_PACKAGE_ACTION = ACTIONS_DIR / "windows-package" / "action.yml"
WINDOWS_PACKAGE_SCRIPT = ROOT / ".github" / "scripts" / "package-windows.ps1"
XRAY_INSTALLER = ROOT / ".github" / "scripts" / "install-pinned-xray-windows.ps1"
GEO_INSTALLER = ROOT / ".github" / "scripts" / "install-pinned-geo-windows.ps1"

HEX64 = re.compile(r"^[0-9a-f]{64}$")
SHA_REF = re.compile(r"^[0-9a-f]{40}$")
USES = re.compile(r"^\s*(?:-\s*)?uses:\s*['\"]?([^\s#'\"]+)", re.MULTILINE)
GEO_RELEASE = re.compile(r"^\d{12}$")

QT_INTERNAL_ACTION = "jurplel/install-qt-action/action@48d3ad6db93f3627c8ee7a0454bc6f3744f7e730"
SETUP_PYTHON_ACTION = "actions/setup-python@ece7cb06caefa5fff74198d8649806c4678c61a1"


def fail(message: str) -> None:
    raise SystemExit(f"release input verification failed: {message}")


manifest_text = MANIFEST_PATH.read_text(encoding="utf-8")
manifest = json.loads(manifest_text)
if manifest.get("schema_version") != 2:
    fail("unsupported release dependency manifest schema")
if "latest" in manifest_text.lower():
    fail("release dependency manifest must not contain floating latest references")

xray = manifest.get("xray", {})
if not re.fullmatch(r"v\d+\.\d+\.\d+", xray.get("version", "")):
    fail("Xray version must be an explicit release tag")
for platform in ("linux-x64", "windows-x64"):
    asset = xray.get("assets", {}).get(platform, {})
    if not asset.get("name"):
        fail(f"missing Xray asset name for {platform}")
    if not HEX64.fullmatch(asset.get("sha256", "")):
        fail(f"missing or invalid Xray SHA256 for {platform}")

geo = manifest.get("geo", {})
rules = geo.get("rules", {})
if rules.get("repository") != "Loyalsoldier/v2ray-rules-dat":
    fail("full Geo routing data must use the pinned Loyalsoldier/v2ray-rules-dat repository")
if not GEO_RELEASE.fullmatch(rules.get("version", "")):
    fail("full Geo routing data must use an explicit timestamped release")
expected_rule_assets = {"geoip.dat", "geosite.dat"}
if set(rules.get("assets", {})) != expected_rule_assets:
    fail("full Geo routing asset set changed without updating verification")
for name in sorted(expected_rule_assets):
    if not HEX64.fullmatch(rules["assets"][name].get("sha256", "")):
        fail(f"missing or invalid Geo SHA256 for {name}")

cn_private = geo.get("cn_private", {})
if cn_private.get("repository") != "Loyalsoldier/geoip":
    fail("CN/private Geo data must use the pinned Loyalsoldier/geoip repository")
if not GEO_RELEASE.fullmatch(cn_private.get("version", "")):
    fail("CN/private Geo data must use an explicit timestamped release")
cn_private_asset = cn_private.get("asset", {})
if cn_private_asset.get("name") != "geoip-only-cn-private.dat":
    fail("CN/private Geo asset name changed without updating verification")
if not HEX64.fullmatch(cn_private_asset.get("sha256", "")):
    fail("missing or invalid Geo SHA256 for geoip-only-cn-private.dat")

legacy = manifest.get("qv2ray_deps", {})
if not isinstance(legacy.get("release_id"), int) or legacy["release_id"] <= 0:
    fail("Qv2ray-deps release_id must be pinned")
if legacy.get("release_tag") != "release":
    fail("Qv2ray-deps release tag must remain explicit")
required_legacy_assets = {
    "curl-x64-windows.7z",
    "grpc-x64-windows.7z",
    "openssl-x64-windows.7z",
}
if set(legacy.get("assets", {})) != required_legacy_assets:
    fail("Qv2ray-deps Windows x64 asset set changed without updating verification")
for name, asset in legacy["assets"].items():
    if not isinstance(asset.get("asset_id"), int) or asset["asset_id"] <= 0:
        fail(f"missing immutable GitHub asset id for {name}")
    if not isinstance(asset.get("size"), int) or asset["size"] <= 0:
        fail(f"missing pinned asset size for {name}")

for source in sorted([*WORKFLOW_DIR.glob("*.yml"), *ACTIONS_DIR.glob("*/action.y*ml")]):
    text = source.read_text(encoding="utf-8")
    for action in USES.findall(text):
        if action.startswith("./"):
            continue
        _, separator, ref = action.rpartition("@")
        if not separator or not SHA_REF.fullmatch(ref):
            fail(f"{source.relative_to(ROOT)}: action {action} is not pinned to a 40-character commit SHA")

installer_text = XRAY_INSTALLER.read_text(encoding="utf-8")
for marker in ("release-dependencies.json", "Get-FileHash", "Xray checksum mismatch"):
    if marker not in installer_text:
        fail(f"shared Windows Xray installer is missing required verification marker: {marker}")

geo_installer_text = GEO_INSTALLER.read_text(encoding="utf-8")
if "releases/latest" in geo_installer_text or "releases/download/latest" in geo_installer_text:
    fail("shared Windows Geo installer must not resolve latest releases")
for marker in (
    "release-dependencies.json",
    "releases/download",
    "Get-FileHash",
    "Geo checksum mismatch",
    "geoip.dat",
    "geosite.dat",
    "geoip-only-cn-private.dat",
):
    if marker not in geo_installer_text:
        fail(f"shared Windows Geo installer is missing required verification marker: {marker}")

package_action = WINDOWS_PACKAGE_ACTION.read_text(encoding="utf-8")
package_script = WINDOWS_PACKAGE_SCRIPT.read_text(encoding="utf-8")
for name in ("windows-release.yml", "windows-vless-vision-package.yml"):
    text = (WORKFLOW_DIR / name).read_text(encoding="utf-8")
    if "uses: ./.github/actions/windows-package" not in text:
        fail(f"{name}: Windows packaging must use the shared action")

if "jurplel/install-qt-action@" in package_action:
    fail("the outer install-qt-action has nested floating references; use the pinned internal action")
for marker in (
    QT_INTERNAL_ACTION,
    SETUP_PYTHON_ACTION,
    "python-version: '3.13.3'",
    "aqtversion: '==3.3.0'",
    "py7zrversion: '==1.0.0'",
    "install-pinned-xray-windows.ps1",
    "install-pinned-geo-windows.ps1",
    "package-windows.ps1",
):
    if marker not in package_action:
        fail(f"the shared Windows action is missing {marker}")

for source in (package_action, package_script):
    if "releases/latest" in source or "releases download latest" in source:
        fail("release packaging must not resolve latest dependencies")

for marker in (
    "geo-routing-full.json",
    "geo-routing-cn-private-ext.json",
    "hysteria2-client.json",
    "geoip-only-cn-private.dat",
    "geo_rules_source",
    "geo_rules_version",
    "geoip_sha256",
    "geosite_sha256",
    "geo_cn_private_source",
    "geo_cn_private_version",
    "geoip_cn_private_sha256",
):
    if marker not in package_script:
        fail(f"the shared Windows package script is missing {marker}")

setup_libs = (ROOT / "libs" / "setup-libs.sh").read_text(encoding="utf-8")
if "releases/latest" in setup_libs:
    fail("setup-libs.sh still resolves the latest Qv2ray-deps release")
for marker in (
    "release-dependencies.json",
    "release_id",
    "asset_id",
    "releases/assets/$ASSET_ID",
    "ACTUAL_SIZE",
    "EXPECTED_SIZE",
    "exit 1",
):
    if marker not in setup_libs:
        fail(f"setup-libs.sh is missing required pinned dependency verification marker: {marker}")
if not re.search(r'if\s+\[\[\s+"\$ACTUAL_SIZE"\s+!=\s+"\$API_SIZE"\s+\]\];\s*then', setup_libs):
    fail("setup-libs.sh no longer fails closed when a downloaded dependency size mismatches its release metadata")

version = (ROOT / "makespec" / "VERSION").read_text(encoding="utf-8").strip()
if not re.fullmatch(r"\d+\.\d+\.\d+", version):
    fail("source release version does not match semantic version X.Y.Z")

print("release input verification passed")
