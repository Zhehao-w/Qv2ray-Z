<p align="center">
  <img src="assets/icons/qv2ray.256.png" width="128" alt="Qv2ray-Z icon">
</p>

<h1 align="center">Qv2ray-Z</h1>

<p align="center">
  A focused Windows continuation of Qv2ray 2.7.0 for modern Xray-core.
</p>

<p align="center">
  <a href="https://github.com/Zhehao-w/Qv2ray-Z/releases/latest"><img src="https://img.shields.io/github/v/release/Zhehao-w/Qv2ray-Z?display_name=tag&label=release" alt="Latest release"></a>
  <a href="https://github.com/Zhehao-w/Qv2ray-Z/actions/workflows/windows-vless-vision-package.yml"><img src="https://github.com/Zhehao-w/Qv2ray-Z/actions/workflows/windows-vless-vision-package.yml/badge.svg?branch=main" alt="Windows package"></a>
  <a href="https://github.com/Zhehao-w/Qv2ray-Z/actions/workflows/xray-compatibility.yml"><img src="https://github.com/Zhehao-w/Qv2ray-Z/actions/workflows/xray-compatibility.yml/badge.svg?branch=main" alt="Xray compatibility"></a>
  <a href="LICENSE"><img src="https://img.shields.io/badge/license-GPLv3-blue.svg" alt="GPLv3 license"></a>
</p>

<p align="center">
  <a href="https://github.com/Zhehao-w/Qv2ray-Z/releases/latest"><strong>Download the latest Windows release</strong></a>
</p>

## What is Qv2ray-Z?

Qv2ray-Z is a personal continuation of the discontinued [Qv2ray](https://github.com/Qv2ray/Qv2ray) desktop client, based on the upstream Qv2ray 2.7.0 codebase.

The project keeps the familiar Qt desktop workflow while narrowing maintenance around a modern Windows + Xray setup. The priorities are correctness, security, configuration safety, stability, a smaller legacy attack surface, and practical day-to-day usability.

Qv2ray-Z is not intended to restore every historical Qv2ray platform, plugin, protocol, or compatibility mode. The primary day-to-day target is modern VLESS with TLS or REALITY and Vision, including REALITY ML-DSA-65 verification where configured.

## Platform

**Supported release target:** Windows 10 version 1809 or later and Windows 11, x64

Qv2ray-Z is maintained and packaged with Qt 6 Widgets, OpenSSL 3, MSVC 2022, and an official Xray-core Windows x64 build. Linux builds are available for diagnostics.

## Download and run

Download the current Windows package from the [Releases](https://github.com/Zhehao-w/Qv2ray-Z/releases) page, extract the ZIP, and launch `Qv2ray-Z.exe` from the extracted folder.

The release package includes:

- `Qv2ray-Z.exe`
- the required Qt and OpenSSL runtimes and Qt plugins
- a verified official Xray-core Windows x64 binary
- `geoip.dat`
- `geosite.dat`
- `geoip-only-cn-private.dat`
- `release-manifest.json` with source, Xray, Geo, Qt, and toolchain metadata

Before upgrading, exit the previous Qv2ray-Z instance and extract the new ZIP into a fresh directory. Versions from 4.1.0 onward use an updated protocol for commands between instances. Copy your existing `config/` directory if you use a portable profile. Keep a copy of the profile for rollback. On a machine without the current Visual C++ x64 runtime, install the Visual C++ Redistributable before launching.

The bundled Xray binary and assets are ready for normal use. Advanced users can still point Qv2ray-Z at custom core or asset paths from Preferences when needed.

## Modern Xray support

The maintained configuration paths currently include:

- VLESS
- Hysteria2 client connections
- modern VLESS `encryption` values preserved verbatim through supported import/export and runtime generation
- TLS
- REALITY
- `xtls-rprx-vision`
- `xtls-rprx-vision-udp443`
- REALITY ML-DSA-65 verification (`pqv` / `mldsa65Verify`)
- TCP
- WebSocket
- mKCP using current Xray-supported fields
- gRPC
- XHTTP
- FinalMask
- modern VLESS share-link import and export
- preservation of unknown / duplicate / raw VLESS query metadata across supported round-trips
- bundled Xray executable discovery
- compatibility with the pinned official Xray-core release

### Configuration safety

Qv2ray-Z preserves configuration data during startup, upgrades, and supported editing and import/export:

- invalid or unsupported profile files are left untouched when startup stops
- legacy profile upgrades save the new settings, groups, and connection files together
- unmanaged connection-root and outbound JSON is preserved during supported graphical edits
- unknown settings, extra server/user entries, and fields not owned by supported single-server editors are preserved instead of being flattened away
- unknown and nested transport fields are preserved instead of being dropped by typed editor round-trips
- unsupported stream-security metadata and opaque TLS certificate fields are preserved rather than silently normalized away
- TLS certificate pins are validated at the final editor and kernel-start boundaries so unsafe preserved JSON cannot bypass the guard
- unknown, duplicate, and raw VLESS query metadata is preserved across supported share-link round-trips
- routing/DNS editor saves preserve unmanaged auxiliary JSON and structured DNS data
- invalid or unreadable routing storage fails closed for dependent connections instead of silently falling back to default routing
- Qv2ray-internal preservation metadata is stripped before the final Xray runtime configuration is generated
- cleanup does not automatically translate retired features into superficially similar modern features

For example, legacy HTTP transport is not migrated to XHTTP, and legacy mKCP Header camouflage is not migrated to FinalMask.

### Disabled or removed legacy surfaces

The maintained product intentionally does not expose or generate several historical Qv2ray/Xray paths that are retired, unsupported by current Xray-core, or no longer useful for this Windows-focused client:

- legacy QUIC transport
- legacy HTTP / H2 / H3 stream transport
- legacy mKCP Header camouflage
- legacy mKCP Seed
- legacy SSD (`ssd://`) share-link import
- obsolete MTProto outbound editor
- external plugin kernels and their Preferences controls
- retired macOS and Android build paths and historical Debian / Snap / RPM packaging paths
- unused inbound and certificate editor placeholders

Some old persisted model fields are intentionally retained for backward compatibility and lossless loading. Their presence in the data model does **not** mean they can be newly created, exported, or passed to modern Xray at runtime. Unsupported runtime fields are rejected or stripped at the final runtime boundary rather than silently migrated to unrelated modern features.

In particular, FinalMask is a current Xray feature and is not treated as legacy transport/header camouflage.

## Import and daily use

Qv2ray-Z keeps the familiar Qv2ray connection workflow while focusing the maintained UI on commonly used paths:

- import modern VLESS and Hysteria2 share links
- import supported configuration files through the advanced import flow
- connect, disconnect, and switch connections from the main window or tray
- use **System Proxy on Connect** as the persistent automatic proxy preference
- use the tray **Enable System Proxy** / **Disable System Proxy** actions as immediate manual commands
- choose a **Routing Mode** from Overview, the tray or Preferences
- use simplified routing presets or advanced custom routing rules
- manage subscription sources, filters and updates under **Groups → Subscription**

The maintained application UI is English-only.

### Connection overview

The top card shows the selected connection or group. The tabs below follow the running connection even when you select a different node.

- **Overview** shows the connected node, duration, transfer rates, session data and speed graph. Click the latency button to test the current connection through its HTTP or SOCKS inbound. Periodic pings and batch tests update the connection list without replacing this result. The Windows system proxy button uses the same session commands as the tray. **Other** indicates a manual proxy or PAC configuration outside Qv2ray-Z's control. The routing menu changes the global default.
- **Statistics** separates this session from saved node totals. Xray reports inbound and outbound traffic separately. These counters overlap, so adding them together would count traffic twice. A dash marks unavailable session data. The graph shows when the API is disabled, waiting for data or temporarily unavailable. Failed reads retry automatically. Reconnecting resets the session counters.
- **Logs** switches between Xray and application logs. Right-click to copy log entries.

### Editing a connection

Hover over a shortened name to see the full text. In the selected connection card, **Edit** opens the graphical editor. If the protocol or routing configuration requires JSON, **Edit** opens the JSON editor directly. Use **•••** to edit JSON or remove the selection. Renaming a connection leaves the running session in place.

In **Route Editor**, choose a connection whose first outbound is an ordinary node. **Copy Existing** copies that node. **Link Existing** follows changes to the source on reconnect. Keep the source connection, including when you reimport a linked profile from JSON.

For a proxy chain, add the outbounds, choose **Chain**, then connect at least two nodes in **Chain Editor**. Choose the chain under **Default Outbound** to use it when no routing rule matches. Xray dials each hop through the previous one without opening extra local ports. Proxy statistics count the chain once at its exit.

In the inbound editor, expand **Advanced settings** for allocation and transport options. In TCP transport settings, select the HTTP header type to edit the request and response.

For standard stream protocols, choose the protocol and server first. The **Security** tab shows the fields used by TLS or REALITY. Expand **Advanced settings** for the Xray routing tag, multiplexing, forward proxy, socket options and FinalMask. Hysteria2 has its own transport options and a separate **Routing tag** control.

In the JSON editor, press **Ctrl+Shift+F** to format a valid object. For an invalid draft, the status line shows the error location. Select **OK** to move the cursor there. **Remove All Comments** strips comments without discarding the rest of an invalid draft.

### Automatic recovery

Enable **Preferences → General Settings → Advanced Behavior → Automatic Recovery** to reconnect the same node after network changes, wake from sleep or an unexpected Xray exit. This option is off by default.

After a network change, Qv2ray-Z waits three seconds for the connection to settle, then checks the RealPing URL through the running local HTTP or SOCKS proxy. The request follows the current routing rules. A second failure three seconds later triggers a reconnect. Choose a reliable test URL that returns HTTP 2xx or 3xx over the route you want to check. Profiles without a supported inbound skip this check.

When Xray exits unexpectedly, Qv2ray-Z waits for the network and schedules one restart without a probe. Use **Cancel recovery** or the tray disconnect action to stop it. A manual disconnect or a new connection request cancels pending recovery. Automatic restarts are limited to one per minute. The feature does not select another node or send periodic test requests.

### Import and groups

In **Import → Share Links**, paste one link per line. Large lists are previewed in batches. The preview counts repeated links and keeps them in the import. Review the preview and click **Import** when the valid count looks right. If some lines are invalid, confirm whether to import only the valid connections. Cancel keeps the original input available for corrections. Closing the import window without confirming writes nothing.

Open **Groups** to search by group, connection name, protocol or address. **Copy** creates independent connections. **Link** shares a connection across groups, so later edits are visible in both. **Move** transfers membership. These operations save immediately as a batch. Removing the final membership deletes the connection after confirmation.

Switching groups or choosing **Save** saves the current group. **Cancel** discards the current draft. **Save and Update Subscription** saves the group, subscription, DNS and routing settings together before downloading. During refresh, exact matches take priority so same-name nodes keep their identity even when reordered. Declining a filtered update cancels it. An incomplete response can add valid entries while retaining unmatched nodes.

**Groups → Subscription** shows the last successful refresh recorded since v4.4 and when the next startup check is due. If your provider sends a `Subscription-Userinfo` header, the page also shows available usage, quota and expiry details. These figures come from the provider and can include other devices. Warnings appear when 90% of the quota is used or expiry is within seven days. Zero usage is shown separately from missing usage data. A failed refresh keeps the previous figures. Changing the subscription address clears them.

When auto-connect, **System Proxy on Connect** and **Qv2ray Proxy → System Proxy** are all enabled, startup subscription checks wait for the proxy to be configured. If startup fails or is cancelled, update manually under **Groups**. Direct and custom proxy downloads keep their existing startup behavior.

When deleting a group, choose **Keep connections** to move its members to the default group. **Delete group and connections** removes the memberships and deletes profiles with no remaining group. Check the permanent deletion count before confirming. The default group is protected.

Right-click a connection to **Copy share link** or **Export profile JSON**. When a link would omit profile settings such as custom DNS, enabled Mux or forward proxy use, the app offers JSON export. This exports the saved profile without adding local runtime settings. **Groups → Export** generates a complete Xray configuration. Links and files can contain credentials. Review them before sharing.

### Hysteria2

Paste a `hy2://` or `hysteria2://` link in **Import**, or choose **New → Hysteria2**. For a QR code, copy the image and choose **Import → Share Links → Paste QR Code**. Qv2ray-Z decodes it locally and adds the link to the text box for review. Plain and Base64 link-list subscriptions use the same importer. A Mack-a link can look like this example.

```text
hysteria2://password@server.example:443?mport=30000-40000&upmbps=50&downmbps=100&peer=server.example&insecure=0&sni=server.example&alpn=h3#Example
```

- **Security** supports a TLS server name (`sni` or `peer`), a SHA-256 certificate pin and optional Salamander or Gecko obfuscation. Gecko defaults to 512–1200 bytes. A link requesting insecure TLS must supply a valid certificate pin.
- **Transport** accepts upload and download estimates in Mbps. Blank fields use automatic control. Older profiles using Brutal show **Brutal (legacy)**. Choose **Automatic** to remove the explicit congestion setting. Check imported estimates against your own connection. Xray may use BBR when the server cannot negotiate Brutal.
- **Port hopping** accepts ranges such as `30000-40000,45000`. The base port stays separate when importing `mport` or `mports`. Enter a fixed interval such as `30` or a random range such as `30-60` in seconds (minimum 5). Mack-a links can omit the interval. Xray defaults to 30 seconds.
- **Advanced settings** supports static Base64 ECH, BBR profiles, congestion control, QUIC idle timeout and keep-alive, path MTU discovery and GSO. Force Brutal requires an upload speed.

Sharing uses the [Hysteria URI format](https://v2.hysteria.network/docs/developers/URI-Scheme/) with extensions when needed. Other clients may ignore bandwidth, hopping or packet-size extensions. Use JSON export for settings that cannot round-trip through a link. To import a full Xray configuration, choose **Import → File or JSON → Import as Complex Config**.

### Network tools

**Tools → Route Inspector** previews a domain, IP address, host with port or HTTP(S) URL using a temporary Xray process. Choose TCP or UDP. The port defaults to 443, or 80 for HTTP. Choose the running configuration, a saved connection or global routing rules. **Preferences → Connection Settings → Test Route** opens the same tool. Save edits before testing.

The preview shows the destination, outbound and matching rule or the default outbound. Global previews include the same inbound and DNS interception rules as simple profiles. For multi-entry rules the inspector shows a sample of the rule contents. Local Xray routing and statistics requests ignore environment proxy settings. It reads the Geo files on disk and never visits the destination. For a hostname, IP rules that require DNS can change the result. **Allow system DNS for IP rules** may send the hostname to your system resolver. The preview cannot reproduce custom DNS, application sniffing or live balancing decisions.

**Tools → Network Diagnostics** checks Xray, Geo files, the system proxy for example.com and Windows loopback exemptions. When connected, it checks listeners and tests your RealPing URL in two ways.

- **Routed request** follows the running Xray rules. It can succeed over a direct route even if the proxy node is down.
- **Node connectivity** tests the active simple proxy profile in a temporary Xray process without bypass rules. Complex and direct profiles skip this check.

A separate system DNS lookup is optional and times out after three seconds. **Copy report** copies version and status details locally, excluding subscription URLs, profiles, credentials and file paths.

### Real latency

Choose **Tools → Test All Connections** or right-click a group or selected nodes and choose **Test Real Latency**. Review the target and choose one to four parallel tests. Each simple profile uses a temporary local Xray process with the candidate outbound and no bypass rules. The active connection and system proxy stay unchanged. Linked nodes with the same effective outbound and DNS settings share a result. When the settings differ, the dialog reports each variant by group and leaves the shared latency in the main list unchanged. Complex profiles are skipped. Sort by latency, retry failures or choose **Cancel** to stop testing and keep completed results visible.

For a single connected node, **Test Real Latency** uses the active connection. The test uses the running HTTP or SOCKS inbound, even if you have changed preferences without restarting Xray. Use an HTTP or HTTPS test URL that returns a 2xx or 3xx status. HTTP errors such as 407 or 502 count as failures. Hover over **Error** for details.

### DNS settings

In **Preferences → DNS Settings**, use **Add DNS** to choose plain DNS, encrypted DNS (DoH), or the system resolver. Select a server to edit its address or domain rules. Matching domain rules take priority over the server list order. Use **Domain Overrides** to map a domain to a specific IP address or alias before Xray queries an upstream server.

In the complex route editor, select **Use custom DNS for this configuration** to edit a connection-specific DNS object. Clear it and save to remove that override and inherit the group or global defaults. Use **FakeDNS settings** to edit the pool independently while inheriting DNS. Unsupported DNS shapes are preserved and must be edited as JSON.

These settings are the defaults for Xray. A connection's own DNS takes priority, followed by its group's DNS override. Native fields in group DNS settings are carried into the runtime configuration. A connection's explicit FakeDNS pool remains in effect when it inherits DNS. Reconnect to apply changes. The DNS page shows the related direct lookups and DNS interception options and links to **Connection Settings**. Applications that resolve domains themselves may still use their own DNS.

### Windows AppContainer loopback exemptions

If a packaged Windows app such as Teams cannot connect while Windows uses a local system proxy, choose **Tools → Loopback Exemptions** in the main window. The manager is also available from **Loopback Exemptions…** in the tray menu and **Preferences → General → AppContainer Loopback → Manage…**. Search for the app by name, package, or SID. Use the checkbox for a single AppContainer. To enable a group's verified related containers together, select the group and choose **Enable Selected**.

**Enable All** and **Disable All** apply to every detected AppContainer, including rows hidden by search or filters. Enabling all lets those apps reach local services and reduces their local network isolation. Exemptions without a detected app appear under **Unmatched exemptions**, where you can remove them explicitly. If Windows cannot read the app list or the exemptions, use **Refresh** before making changes.

Windows may ask for administrator approval when you apply a change. Exemptions take effect immediately and stay in Windows after you disconnect or exit Qv2ray-Z. Use **Refresh** to detect newly installed apps before choosing whether to grant them an exemption.

### Launch apps through the proxy

Open **Tools → Launch Apps through Proxy** in the main window, choose **Add App…**, and select the Windows executable. Select a saved app and click **Launch through Proxy**, or launch it directly from the tray's **Launch Apps through Proxy** menu. The list is saved in your Qv2ray-Z profile.

Connect to a server with an HTTP inbound before launching. Qv2ray-Z passes the active HTTP proxy to the new process through `HTTP_PROXY` and `HTTPS_PROXY` and adds loopback addresses to `NO_PROXY`. This also works with Windows system proxy disabled. The app and any relevant child processes must honor these variables. For apps such as Antigravity, exit any running copy first so the new process can receive the settings.

## Desktop improvements

Qv2ray-Z keeps the desktop workflow intentionally compact while modernizing the parts that matter for daily use:

- simplified routing presets: **Global Proxy**, **Bypass Mainland China**, **Direct**, and **Custom**
- improved Mainland China routing behavior and synchronized tray/Preferences state
- flat connection list with optional Grouped view
- clear separation between connection **Name** and internal Xray **Outbound Tag**
- first-launch sizing that gives the Connection pane more room while preserving saved user geometry
- connection rows sized to avoid clipping underscores and descenders
- stable Connect / Disconnect button width so connection state changes do not shift the header layout
- consistent full-surface hover feedback for neutral actions while retaining semantic Connect / Disconnect colors
- **System Proxy on Connect** surfaced under Preferences → General without changing the existing automatic proxy lifecycle semantics
- modernized Qt Widgets styling
- reduced legacy and obsolete UI paths
- quieter connection and proxy notifications for fresh configurations
- existing realtime speed chart and traffic statistics retained

## Routing

The simplified routing presets are built on the existing Qv2ray routing model.

In **Preferences → Advanced Route Settings**, open **Block**, **Proxy**, or **Direct** to edit its domain and IP rules. In Mainland China bypass mode, **Automatic** resolves domains when a custom IP rule needs them. With built-in IP rules only, it resolves if no rule matches. Outside Mainland China bypass, it uses the available address. Choose an explicit strategy to override Automatic. With **Look up IPs if no rule matches**, a domain match may take effect before any IP lookup.

Switching through a preset and back to **Custom** restores your custom selections in the current Preferences session. While connected, saving changes to the routing flags prompts you to reconnect. Use **Export Scheme** to back up the advanced rules as JSON. **Import Scheme** validates the file before asking to replace the draft.

For example, **Bypass Mainland China** sends:

- private / LAN traffic → Direct
- custom Block / Proxy / Direct rules are evaluated before the Mainland China rules, subject to the DNS lookup strategy
- `geoip:cn` → Direct
- `geosite:cn` → Direct
- other traffic → Proxy

The tray **Routing Mode** menu shows the current default. **Global Proxy**, **Bypass Mainland China** and **Direct** save and reconnect immediately when connected. **Custom…** opens Connection Settings. Group overrides and connections with their own routing still take precedence.

Connection validation runs in the background. The previous connection remains active during the check. Disconnecting cancels a pending switch.

**Preferences → Kernel Settings** shows the bundled version from the release manifest when the packaged executable is selected. **Check Core** verifies the selected executable and required Geo files and reports the result inline. The statistics port is reserved only when the Statistics API is enabled and the app was started without `--noAPI`. **Launch at Login** is applied when you confirm Preferences. For Windows system proxy, enable a plain HTTP inbound without authentication. Each feature prefers `http_IN` when compatible, then the first HTTP endpoint it supports. Geo Rules can use authenticated HTTP and falls back to SOCKS.

To update the three Loyalsoldier Geo data files, open **Preferences → Connection Settings → Geo Rules** and click **Update**. While connected, downloads pass through the active Xray inbound and follow its routing rules. While disconnected, downloads use the **Qv2ray Proxy** preference. Qv2ray-Z verifies the files before saving them and asks before replacing files in a custom assets directory. After an update, focus a domain or IP rule editor to use the new completion tags. Reconnect once after the files change to load the data into Xray. If the files already match the latest release, Qv2ray-Z records their verified versions without replacing them.

## Release integrity

Windows PR checks and tagged releases use the same MSVC 2022 x64, Qt 6, and vcpkg build. The dependency step compiles and caches Release binaries. Both workflows run the regression suites, check an application-generated Hysteria2 configuration with the pinned Xray binary, validate Xray and Geo assets, and check that the staged app starts with its packaged Qt and OpenSSL DLLs. A tagged build publishes the ZIP and SHA-256 checksum.

The Xray compatibility workflow checks Vision, XHTTP, FinalMask and Hysteria2 with the pinned Xray version. To check the latest stable upstream release, run **Xray compatibility** manually with **Test the latest stable upstream release** selected.

The SDK and toolset pins are in `.github/release-dependencies.json`. Windows packages use OpenSSL 3.5 LTS from the SHA-512-pinned port in `.github/vcpkg-ports/openssl`. The registry commit and Windows package list are in `vcpkg.json`. Curl, OpenSSL, gRPC, Protobuf, and libuv are resolved from that registry commit. The [quirc](https://github.com/dlbeer/quirc) submodule is linked statically for QR import (ISC license). The generated `release-manifest.json` records the actual Qt, MSVC, and dependency versions along with source and Xray/Geo provenance.

Dependency changes on `main` warm the shared Windows cache for future PRs and release tags. A tag can use the cache once that build has saved it.

### Build on Windows

Use CMake 3.25 or later, Ninja, an x64 Developer PowerShell with the MSVC toolset pinned in `.github/release-dependencies.json`, and the pinned Qt MSVC 2022 x64 SDK. Initialize Git submodules, check out Microsoft vcpkg at the commit in `vcpkg.json`, and run `bootstrap-vcpkg.bat -disableMetrics` there. Set `QvVcpkgRoot` and `QvQtRoot` to those installations before running:

```powershell
cmake -S . -B build -G Ninja `
  -DCMAKE_BUILD_TYPE=Release `
  -DCMAKE_TOOLCHAIN_FILE="$QvVcpkgRoot/scripts/buildsystems/vcpkg.cmake" `
  -DVCPKG_OVERLAY_TRIPLETS="$PWD/.github/vcpkg-triplets" `
  -DVCPKG_TARGET_TRIPLET=x64-windows-release -DVCPKG_HOST_TRIPLET=x64-windows-release `
  -DQt6_ROOT="$QvQtRoot" -DBUILD_TESTING=ON -DQV2RAY_BUILD_ROUTING_UI_SAFETY=ON
cmake --build build
$env:Path = "$QvQtRoot/bin;$PWD/build/vcpkg_installed/x64-windows-release/bin;$env:Path"
ctest --test-dir build --output-on-failure
cmake --install build --prefix "$PWD/build/deployment"
```

The install step stages the Qt and dependency runtimes. The shared Windows packaging action adds and validates the pinned Xray and Geo assets.

For a new release, update `makespec/VERSION` and add the corresponding file in `docs/release-notes/`. After the commit lands on `main`, push the matching `vX.Y.Z` tag.

## Compatibility and scope

Qv2ray-Z is intentionally Windows-focused and conservative about new features. Current maintenance emphasizes stable behavior with modern official Xray-core, preservation of imported and subscription-created configuration data, removal of retired or unreachable legacy paths, and focused UI cleanup without broad rewrites of proven runtime behavior.

Existing configuration data is handled conservatively: cleanup work avoids destructive automatic migration and avoids silently rewriting unrelated or unknown configuration fields.

The maintained graphical connection types include VLESS and Hysteria2. Legacy features that are no longer supported by modern Xray-core or by the maintained Windows product may be unavailable even if they existed in historical Qv2ray releases.

## Based on Qv2ray

Original project: [Qv2ray/Qv2ray](https://github.com/Qv2ray/Qv2ray)

Qv2ray-Z continues from the upstream Qv2ray 2.7.0 codebase. Original copyright notices, attribution, project history, and applicable third-party notices are retained.

Qv2ray-Z remains licensed under the [GNU General Public License version 3](LICENSE).
