# Installing JobU

JobU requires CMake 3.20+, a C++20 compiler, fmt, nlohmann_json and libcurl
7.85+. SQLite3 is required when `JB_BUILD_SQLITE_DRIVER=ON` (the default), which
also builds `jobud`. Developer tests additionally require Catch2 and OpenSSL.
The default build enables tests and the C++ client example.

Since API 1.6, the daemon uses database format 5. API 1.7 retains that format
and reads legacy attribute documents without migration. Older database formats,
including 4, are rejected unchanged; the daemon performs no automatic migration
or reset. When replacing an older-format database, deliberately choose a fresh
path and preserve existing data. See
[format rejection and manual procedures](operations.md#format-rejection-recovery-and-troubleshooting).

Use a fresh build directory when choosing an installation prefix:

```sh
cmake -S . -B .bld-install -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_INSTALL_PREFIX=/opt/jobu \
    -DBUILD_TESTING=OFF -DJB_BUILD_EXAMPLES=OFF
cmake --build .bld-install --parallel
DESTDIR=/tmp/jobu-stage cmake --install .bld-install
```

`DESTDIR` stages files beneath `/tmp/jobu-stage`; it is never compiled into
runtime defaults. Omit it for installation at the configured prefix. Runtime/full
installation creates the missing normal private-prefix directories described
below. Installation creates no users, active configuration, databases, locks or
sockets, and never activates/restarts a service. Binaries are installed without
setuid/setgid permissions. External libraries are not bundled; use the runtime
dependencies appropriate to the build host and toolchain.

## Install components and files

`cmake --install` installs all components. Select one with `--component Runtime`,
`--component Development` or `--component Documentation`:

| Component | Default destination relative to the installation prefix |
| --- | --- |
| Runtime | `bin/jobud`, `bin/jobuctl`; `share/jobu/jobud.ini.example`; configuration guide at `etc/README.md` for the normal config layout, otherwise `share/jobu/configuration-README.md`; normal private directories below; systemd assets and readiness probe in `share/jobu/services`; selected system profile also stages `lib/systemd/system/jobud.service` |
| Development | Static libraries and `cmake/JobU` package metadata in the configured library directory; headers in `include/jb/<module>`; buildable C++ example sources in `share/jobu/examples/jobu-client` |
| Documentation | Manual entry point, installation/configuration/operations/observability/CLI/client/cron/secret guides, systemd setup, and protocol references/examples in the configured documentation directory |

GNUInstallDirs controls the binary, library, include, data and documentation
destinations. Explicit manifests exclude planning documents, shared evidence,
test helpers and application-private libraries. Reinstalling refreshes the
sample and templates while leaving an operator's active `jobud.ini` and data
untouched. An active configuration is optional; the installed configuration guide
contains the repeat-safe initial-copy and validation commands.

## Fresh private-prefix installation

As an ordinary user, choose a short writable prefix and a fresh build directory:

```sh
cmake -S . -B .bld-private -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_INSTALL_PREFIX="$HOME/jobu" -DJB_JOBU_SYSTEMD_PROFILE=none \
    -DBUILD_TESTING=OFF -DJB_BUILD_EXAMPLES=OFF
cmake --build .bld-private --parallel
cmake --install .bld-private
"$HOME/jobu/bin/jobud"
```

At the exact configured prefix, a fresh installation starts with no INI and no
preparatory directory commands. From another terminal, confirm RPC readiness:

```sh
"$HOME/jobu/bin/jobuctl" --timeout 1000 system info
```

Stop the foreground daemon with Ctrl-C. To customize settings later, use
`$HOME/jobu/etc/README.md`: its initial-copy command refuses existing files and
symlinks, creates a mode-0600 INI with a scoped restrictive umask, then shows
`--check-config --config` and normal startup. Review new sample settings manually
on upgrades; there is no automatic merge. Explicit `--config` requires its file.

| Normal prefix directory | Mode when newly created |
| --- | --- |
| `etc`, `var` | 0755 |
| `var/lib`, `var/run` | 0700 |

Each operational directory is provisioned only when its configured path exactly
equals its normal prefix default. Runtime/full installs create these directories;
Development-only and Documentation-only installs do not. The config guide is
mode 0644. Existing directories retain ownership, modes and contents; the prefix
and existing ancestors are preserved. A file or symlink occupying a managed
directory is preserved and reported as a collision.

Custom/external paths require explicit provisioning. A root installation does
not infer a later daemon account: dedicated-account deployments still need the
ownership and directory setup in the systemd guide. Existing mode-0750
administrative runtime directories remain operator-owned. Installation never
repairs an unsuitable existing tree; startup validation remains authoritative.

Every component includes `share/jobu/LICENSE`, `THIRD_PARTY_NOTICES.md` and its
own `share/jobu/package/build-info-<component>.txt`. Build information reports
the concrete producer, source revision/state, project and RPC versions, build
options, dependency versions and configured absolute operational paths.

Headers preserve the module layout, including `jb/jobu/client`, `jb/jobu/cli`,
`jb/jobu/http`, `jb/jobu/sqlite`, `jb/db/sqlite` and `jb/net/http`. Core also
installs `event_loop_backend.hpp`, `object_priv.hpp`, `signal_priv.hpp`,
`thread_context.hpp` and `timer_heap.hpp`, because public headers need them
transitively. These are implementation support, not independently supported APIs;
include their owning public headers. Static reusable libraries are built with PIC.

Select `JB_JOBU_SYSTEMD_PROFILE=system` or `custom` to generate a matching Linux
unit. The default `none` installs source data and setup/probe instructions only.
The `.service.in` source retains placeholders; use the generated `.service`.
Native managed-service acceptance has a separate gate.

## macOS developer installation

macOS supports ordinary-user development, installation under `$HOME/jobu`, and
temporary foreground execution. Linux is the deployment target. macOS service
deployment and packaging are excluded by user decision; they are not pending
installation steps. This workflow requires no sudo, account creation, privilege
drop, launchd plist, or login/boot job.

Use the prerequisites above plus Ninja, with dependencies already available to
CMake. Supply `CMAKE_PREFIX_PATH` or package-specific locations such as
`Catch2_DIR` for your environment when needed; another developer's absolute
dependency paths are not portable. Start with a fresh build directory:

```sh
cmake -S . -B .bld-macos -G Ninja \
    -DCMAKE_BUILD_TYPE=Debug -DCMAKE_INSTALL_PREFIX="$HOME/jobu" \
    -DJB_BUILD_SQLITE_DRIVER=ON -DBUILD_TESTING=ON -DJB_BUILD_EXAMPLES=ON \
    -DJB_JOBU_SYSTEMD_PROFILE=none
ninja -C .bld-macos -j 6
ninja -C .bld-macos install
```

If `.bld-macos` already exists, inspect its cached prefix and all three
`JB_JOBU_*DIR` values before reuse, or choose a new build directory. An older
`.bld` configured for `/usr/local` is not a home-prefix build. Installation uses
the configured prefix directly, without `DESTDIR` or an install-time override.

The executables are `$HOME/jobu/bin/jobud` and `$HOME/jobu/bin/jobuctl`; the
sample is `$HOME/jobu/share/jobu/jobud.ini.example`. With the default directory
layout, manuals are under `$HOME/jobu/share/doc/deferra`, headers under `include/jb`,
and SDK metadata under `lib/cmake/JobU`. Use `-DCMAKE_PREFIX_PATH="$HOME/jobu"`
for an external SDK consumer. Inspect the install manifest for the actual
configured destinations. Installed binaries still require compatible native
libraries; this installation is not a self-contained distributable package.

The compiled operational defaults are `$HOME/jobu/etc/jobud.ini`,
`$HOME/jobu/var/lib/jobu.sqlite3`, and `$HOME/jobu/var/run/jobud.sock`, with the
home directory expanded at configure time. Installation creates no active
configuration or database. The Runtime install provisions the normal private
directories and installs `$HOME/jobu/etc/README.md` as described above.
Inert systemd examples under `share/jobu/services`
are data only and need no action on macOS. Follow
[macOS foreground operation](operations.md#macos-foreground-operation) to
start and stop the daemon manually.

## Producing and extracting Linux TGZ artifacts

Start from a fresh, clean checkout of the selected release revision and a fresh
build directory. Keep the checkout unchanged from CMake configuration through
compilation and packaging. After a source or revision change, start again with
a fresh checkout and build directory.

Use a single-config generator, such as Ninja or Unix Makefiles, with an explicit
`CMAKE_BUILD_TYPE=Release` and compiler path mapping enabled. CPack rejects
multi-config producers (including Ninja Multi-Config) and an empty build type;
`cpack -C Release` does not choose the configuration of a single-config build.
These restrictions apply to packaging; ordinary multi-config builds remain
available. Ordinary developer builds leave `JB_PACKAGE_REMAP_PATHS` off;
CPack refuses those builds rather than
publishing checkout/build paths from diagnostics or debug information. The
native Linux packaging inspection uses `ldd` and `strings` from the host's
runtime/compiler tools. The compiler must support `-ffile-prefix-map`.

```sh
cmake -S . -B .bld-package -G Ninja -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_INSTALL_PREFIX=/usr \
    -DJB_JOBU_SYSTEMD_PROFILE=system \
    -DJB_JOBU_SYSCONFDIR=/etc/jobu -DJB_JOBU_STATEDIR=/var/lib/jobu \
    -DJB_JOBU_RUNDIR=/run/jobu \
    -DBUILD_TESTING=OFF -DJB_BUILD_EXAMPLES=OFF -DJB_PACKAGE_REMAP_PATHS=ON
cmake --build .bld-package --parallel
cpack --config .bld-package/CPackConfig.cmake -G TGZ -C Release -B .bld-package/artifacts
```

One invocation generates Runtime, Development and Documentation `.tar.gz`
archives plus a `.sha256` archive checksum, `.files.sha256` payload inventory and
`.directories.txt` directory/mode inventory for each. Keep all three sidecars with
their archive. Names identify JobU's project
version, producer OS/distribution and architecture; RPC API 1.7 is a separate
metadata field. Each archive contains a prefix-relative tree, without a wrapper
directory, so components can be extracted into the same selected prefix.
Absolute or escaping GNUInstallDirs destinations are rejected for packaging;
ordinary CMake installation remains available for those layouts. Source archive
generation is disabled: package inputs are the explicit installed file lists.

For each chosen archive, verify the checksum before extracting it into a fresh
staging directory:

```sh
cd .bld-package/artifacts
sha256sum -c JobU-<version>-<platform>-<architecture>-runtime.tar.gz.sha256
mkdir -p /tmp/jobu-extracted
tar -xzf JobU-<version>-<platform>-<architecture>-runtime.tar.gz -C /tmp/jobu-extracted
(cd /tmp/jobu-extracted && sha256sum -c /absolute/path/to/JobU-<version>-<platform>-<architecture>-runtime.tar.gz.files.sha256)
```

Substitute the actual generated filename. The same commands apply to Development
and Documentation. Each archive's sorted `.files.sha256` sidecar covers every
payload file; run `sha256sum -c` on it from the extraction root. Runtime's
`build-info-runtime.txt` includes dependencies captured from its staged binaries.
Private-layout Runtime archives retain empty private leaves and their modes;
they contain neither an active INI nor a live database.
Required shared libraries, the C/C++ runtime, and any SDK dependency headers/libraries remain
external; archives are specific to the producer platform and toolchain. Building
on another distribution or libc produces a distinct artifact, not evidence that
the original archive is portable there. macOS packaging is excluded from the
developer workflow and is not tested or claimed.

The `jobu-package-test` and `jobu-sdk-test` gates keep scratch work in private
`/tmp` directories. The package gate owns its nested SDK work too. Completed SDK
consumer builds are removed after their audits; on success or normal test failure,
the runner saves the latest logs in `<build>/jobu-test-logs/<test-name>` and removes
the scratch tree. Passing package archives and sidecars remain in
`<build>/jobu-artifacts`. A killed runner or CTest timeout can leave scratch until
it is removed or the machine restarts.

Retained Linux package evidence used these x86_64 producers; older OS/runtime
versions are not established by that evidence. This table records those runs,
not a version pin for today's CI (`ubuntu-latest` and `alpine:latest`):

| Producer | C / C++ runtime | fmt / libcurl / SQLite |
| --- | --- | --- |
| Ubuntu 24.04 | glibc 2.39 / libstdc++ 13 | 9.1.0 / 8.5.0 / 3.45.1 |
| Alpine 3.22 | musl 1.2.5 / libstdc++ 14 | 11.2.0 / 8.14.1 / 3.49.2 |

Supply the matching distribution's runtime packages for fmt, libcurl, SQLite
and the C/C++ runtime, including libcurl's transitive dependencies. Use the
archive's native dependency report to check the actual shared-library names;
SDK consumers additionally need compatible development headers/libraries.

Source revision and state are captured during CMake configuration, using a
read-only Git HEAD lookup and whether that checkout differs. They are not
refreshed during rebuilding or packaging, and later source changes are not
detected. Their validity relies on the unchanged-checkout workflow above.
In a colocated jj working copy, a modified build
is identified as a base revision plus `modified`, not as a clean landed revision.
For an exported source tree, supply `JB_PACKAGE_SOURCE_REVISION` and
`JB_PACKAGE_SOURCE_STATE` (`clean`, `modified`, or `unknown`) explicitly; absent
provenance is recorded as unknown. Build metadata does not copy arbitrary compiler
flags or environment contents into the package.

Extraction does not rewrite compiled operational defaults. For example, extracting
the `/usr` profile into `/tmp/jobu-extracted` leaves its config/state/socket defaults
at `/etc/jobu`, `/var/lib/jobu` and `/run/jobu`. A foreground smoke test must supply
explicit protected paths or use a producer configured for its actual private
prefix. No extraction creates accounts, activates services, starts a daemon, or
overwrites an active config/database. Stop the daemon deliberately before replacing
running binaries. For an existing prefix, use the directory-preserving upgrade
policy from the installed configuration guide. With GNU tar:

```sh
tar --extract --gzip --file /path/to/runtime.tar.gz \
    --directory /path/to/existing-prefix --no-overwrite-dir
```

With BusyBox tar (Alpine):

```sh
tar --extract --gzip --file /path/to/runtime.tar.gz \
    --directory /path/to/existing-prefix -o --no-same-permissions
```

These policies preserve existing directory ownership and modes, including a 0750
runtime leaf. BusyBox creates new entries with archived modes subject to umask.
Ordinary extraction can reapply archived 0700 over an existing 0750 directory;
arbitrary extraction commands do not carry the preservation guarantee.
Compare an active config with the new `jobud.ini.example`, then
apply selected changes and run `--check-config` under the intended identity.
There is no database upgrade script; older formats are rejected without migration.

The package gate compares extracted payloads across repeated generation, verifies
their checksums and manifests, and exercises packaged foreground binaries and
external SDK consumers. It does not require byte-identical compressed archives
whose container timestamps can differ, or establish managed-service deployment.

## Using the installed SDK

Install the Development component and select the required package components:

```cmake
cmake_minimum_required(VERSION 3.20)
project(my_application LANGUAGES CXX)
find_package(JobU CONFIG REQUIRED COMPONENTS Core)
add_executable(my_application main.cpp)
target_link_libraries(my_application PRIVATE JobU::core)
```

Configure with `-DCMAKE_PREFIX_PATH=/opt/jobu` (or the actual staged SDK prefix).
Use namespaced headers such as `<jb/core/json.hpp>` and
`<jb/jobu/client/control_client.hpp>`. Targets supply C++20, include directories
and transitive link dependencies; do not add checkout paths or individual
archives to the consumer. The libraries are static and PIC, including Core for
use in another shared library. No PHP bindings or stable binary ABI are promised.

| Package component | Imported targets | Additional requirements |
| --- | --- | --- |
| Core (default when omitted) | `JobU::core` | fmt |
| Tui | `JobU::tui` | Core and `JB_BUILD_TUI=ON` in the producer |
| Net | `JobU::net` | Core |
| Db | `JobU::db` | Core |
| Rpc | `JobU::rpc` | Core |
| Jobu | `JobU::jobu` | Core, Net, Db, Rpc |
| Client | `JobU::jobu-client` | Jobu, Rpc |
| SQLite | `JobU::db-sqlite`, `JobU::jobu-sqlite` | Db, Jobu, SQLite3; built with `JB_BUILD_SQLITE_DRIVER=ON` |
| HTTP | `JobU::net-http`, `JobU::jobu-http` | Net, Jobu, CURL 7.85+ |
| CLI | `JobU::jobu-cli` | Jobu, Core |

The Jobu component includes `<jb/jobu/scheduler.hpp>`,
`<jb/jobu/execution_events.hpp>` and `<jb/jobu/retry_mode.hpp>`. Link
`JobU::jobu` to observe `attempt_started`, `attempt_finished`, `retry_scheduled`
and `run_finished` through receiver-aware connections. Event values own their
data; copy borrowed direct-delivery arguments if retaining them. Subscribe
before `Scheduler::start()`, which can dispatch synchronously. The public header
documents owner-thread, dependency-lifetime and direct-observer restrictions.
These diagnostics have no replay or durable audit guarantee; see
[execution events](observability.md#execution-events).

Package components select dependency discovery; they are distinct from the
Runtime/Development/Documentation installation components. Core and Client do
not discover SQLite, CURL, Catch2 or nlohmann_json. The generic Jobu component and
its execution signals likewise require no concrete SQLite, CLI or HTTP runner.
The producer still needs its
documented build dependencies. HTTP consumers using the system client link both
HTTP targets; the executor's generic HTTP-client interface does not itself
require libcurl. Unknown or unavailable required components reject the package
lookup. Optional components expose `JobU_<Component>_FOUND` without rejecting
otherwise satisfied required components. Repeated lookups can request additional
components.

Metadata uses project version `0.1.0`, independently of RPC API 1.7. An explicit
version request must match exactly; compiled archives retain CMake's architecture
check. Consumers also need a compatible compiler, C++ runtime and external
libraries. The SDK does not bundle these dependencies.

The default prefix-relative SDK layout can be copied or moved and discovered
from its new prefix. Absolute GNUInstallDirs destinations outside that prefix
are not relocatable. SDK relocation does not rewrite compiled daemon/client
operational defaults. See [the client guide](cpp-client.md) to build the installed
example and supply its endpoint explicitly.

### TUI SDK

The experimental `jb::tui` library provides a headless C++20 widget tree with
geometry, box layouts, visibility and cell-based painting. The `JB_BUILD_TUI`
CMake option defaults to `OFF`. These commands build the library and stage the
SDK in a private prefix.

```sh
cmake -S . -B .bld-tui -G Ninja -DCMAKE_BUILD_TYPE=Debug -DJB_BUILD_TUI=ON
cmake --build .bld-tui
cmake --install .bld-tui --component Development --prefix "$PWD/.bld-tui/sdk"
```

A separate consumer can find the staged SDK through `CMAKE_PREFIX_PATH` and
link `JobU::tui`. Save this as `tui-example/CMakeLists.txt` and any one example
below as `tui-example/main.cpp`.

```cmake
cmake_minimum_required(VERSION 3.20)
project(tui_example LANGUAGES CXX)
find_package(JobU CONFIG REQUIRED COMPONENTS Tui)
add_executable(tui_example main.cpp)
target_link_libraries(tui_example PRIVATE JobU::tui)
```

Build and run from the same directory where you staged the SDK. All three examples
render frames in memory and exit silently on success. They leave the terminal
untouched.

```sh
cmake -S tui-example -B tui-example/build -DCMAKE_PREFIX_PATH="$PWD/.bld-tui/sdk"
cmake --build tui-example/build
./tui-example/build/tui_example
```

Construct `jb::tui::Application` first and destroy it last. A Core-only
application is insufficient. Construct, use and fully destroy every widget
and layout on the TUI application's thread, including hidden trees, inactive
layouts and layouts returned by `take_layout()`. Complete deferred deletions
before application teardown. Root widgets and all layouts require the
application's event loop to be current at construction. Child widgets inherit
their parent's loop. Measurement and synchronous resize work before `exec()`
or any event processing.

#### Updating a label

The root owns the label. Give it a rectangle in the root's coordinates and
show both widgets. Process the initial frame before changing the text so that
the application paints both states.

```cpp
#include <jb/core/event_loop_types.hpp>
#include <jb/tui/application.hpp>
#include <jb/tui/label.hpp>
#include <jb/tui/widget.hpp>

int main()
{
    jb::tui::Application app{0, nullptr};
    jb::tui::Widget      root;
    root.resize({.width = 30, .height = 3});

    auto* label = new jb::tui::Label{"JobU: ready", &root};
    label->set_geometry({.x = 1, .y = 1, .width = 20, .height = 1});
    if (!label->show() || !root.show()) {
        return 1;
    }

    if (app.process_events(jb::core::EventFlag::Tasks) == jb::core::ProcessEventsResult::Failed) {
        return 2;
    }

    label->set_text("JobU: running");
    return app.process_events(jb::core::EventFlag::Tasks) == jb::core::ProcessEventsResult::Failed ? 3 : 0;
}
```

`Label` copies the original UTF-8 bytes. The view from `text()` remains valid
until the text changes or the label is destroyed. The label displays one line,
initially aligned with `AlignLeft | AlignVCenter` and shortened with
`TextElideMode::ElideRight`. Changes to text, effective alignment or elision
mode request a deferred repaint. Multiple changes can share a frame.

A label suggests one row of content. Its preferred width is the full display
width of the first line. Measurement starts at the configured left margin.
Tabs advance to the next multiple of eight in widget-local coordinates.
The label's minimum width is one column for any nonempty input, even if it
displays nothing, and zero for empty input. Both hints include the margins
around that content. The manually positioned label above keeps its rectangle
when the text changes.

#### Resizing nested layouts

Give the root its initial size and call `resize()` when the available space
changes. The application neither sizes the root from its hints nor monitors
physical terminal resizes.

Here the root stacks a title and a row vertically. The row arranges two labels
horizontally. At 20 × 7 the labels receive nine and eight columns. Resizing to
10 × 5 immediately reduces them to four and three. Changing the right label
to `ready!` gives it one column from the left label on the next task drain.
Changing it to `busy!!` only repaints.

```cpp
#include <jb/core/event_loop_types.hpp>
#include <jb/tui/application.hpp>
#include <jb/tui/box_layout.hpp>
#include <jb/tui/geometry.hpp>
#include <jb/tui/label.hpp>
#include <jb/tui/widget.hpp>

int main()
{
    jb::tui::Application app{0, nullptr};
    jb::tui::Widget      root;
    root.resize({.width = 20, .height = 7});
    root.set_contents_margins(1, 1, 1, 1);

    auto* title = new jb::tui::Label{"Status", &root};
    auto* row   = new jb::tui::Widget{&root};
    auto* left  = new jb::tui::Label{"alpha", row};
    auto* right = new jb::tui::Label{"bravo", row};

    auto* horizontal = new jb::tui::HBoxLayout{row};
    if (!horizontal->add_widget(left, 1)) {
        return 1;
    }
    horizontal->add_spacing(1);
    if (!horizontal->add_widget(right, 1) || !row->set_layout(horizontal)) {
        return 2;
    }

    auto* vertical = new jb::tui::VBoxLayout{&root};
    if (!vertical->add_widget(title)) {
        return 3;
    }
    vertical->add_spacing(1);
    if (!vertical->add_widget(row, 1) || !root.set_layout(vertical)) {
        return 4;
    }
    if (!title->show() || !left->show() || !right->show() || !row->show() || !root.show()) {
        return 5;
    }

    auto drain = [&app] {
        return app.process_events(jb::core::EventFlag::Tasks) != jb::core::ProcessEventsResult::Failed;
    };

    // The title and row use root coordinates. Both label positions are local to the row.
    using jb::tui::Rect;
    if (!drain() || root.contents_rect() != Rect{.x = 1, .y = 1, .width = 18, .height = 5} ||
        title->geometry() != Rect{.x = 1, .y = 1, .width = 18, .height = 1} ||
        row->geometry() != Rect{.x = 1, .y = 3, .width = 18, .height = 3} ||
        left->geometry() != Rect{.width = 9, .height = 1} ||
        right->geometry() != Rect{.x = 10, .width = 8, .height = 1}) {
        return 6;
    }

    auto matches_small_layout = [&](Rect expected_left, Rect expected_right) {
        return root.contents_rect() == Rect{.x = 1, .y = 1, .width = 8, .height = 3} &&
               title->geometry() == Rect{.x = 1, .y = 1, .width = 8, .height = 1} &&
               row->geometry() == Rect{.x = 1, .y = 3, .width = 8, .height = 1} && left->geometry() == expected_left &&
               right->geometry() == expected_right;
    };

    // Both layouts finish synchronously. A changed hint waits for the next frame.
    root.resize({.width = 10, .height = 5});
    Rect const resized_left{.width = 4, .height = 1};
    Rect const resized_right{.x = 5, .width = 3, .height = 1};
    if (!matches_small_layout(resized_left, resized_right)) {
        return 7;
    }
    right->set_text("ready!");
    if (!matches_small_layout(resized_left, resized_right)) {
        return 8;
    }

    auto negotiated = [&] {
        return matches_small_layout({.width = 3, .height = 1}, {.x = 4, .width = 4, .height = 1});
    };
    if (!drain() || !negotiated()) {
        return 9;
    }

    // Equal hints leave the allocation intact.
    right->set_text("busy!!");
    return drain() && negotiated() ? 0 : 10;
}
```

#### Installing and replacing layouts

A widget can own several heap-allocated layouts and activate one at a time.
Passing the host to a layout constructor establishes ownership only.
`set_layout()` activates a fully constructed layout and takes ownership if
it was parentless. An occupied host rejects a different layout. A rejected
candidate keeps its previous owner.

Layouts borrow widgets. Each active item must be a direct child of the host
with no other active manager. Installation validates any items added in
advance. Adding an item neither reparents nor shows it. Nest layouts through
container widgets such as the row above. Removing an item preserves the
widget's parent, visibility and geometry.

Use `take_layout()` before installing a replacement. The caller now owns the
detached layout and must reinstall or destroy it. It retains its borrowed
items for revalidation on installation. The widgets stay with their parent.

#### How boxes divide space

`set_contents_margins(left, top, right, bottom)` insets the local `rect()` to
form `contents_rect()`. Each extent can shrink to zero independently. Layouts
and label text use that inner rectangle. Manual child coordinates and clipping
still use the outer rectangle.

`size_hint()` and `minimum_size_hint()` describe a widget's outer size.
A base widget adds its margins to its active layout's hints, starting from
zero without a layout. A parent box counts each child's margins exactly once.
A locally hidden item keeps its place and last geometry but contributes no
size. A hidden container can still measure its locally shown children.

Use `set_size_policy(horizontal, vertical)` to control managed sizing.
A widget defaults to `Preferred` on both axes. A label defaults to
`Preferred` horizontally and `Fixed` vertically.

| Policy | Normal lower bound | Growth along the box |
| --- | --- | --- |
| `Fixed` | Preferred size | None, even with stretch |
| `Minimum` | Preferred size | May grow |
| `Preferred` | Minimum hint | May grow |
| `Expanding` | Minimum hint | First choice without explicit stretch |

Boxes have no automatic gaps. `add_spacing(cells)` reserves a fixed gap and
`add_stretch(weight)` adds a flexible spacer with zero intrinsic size. Both
remain in the box when neighboring widgets hide.

- **Surplus** goes first to growable widgets with positive `add_widget()`
  stretch and flexible spacers, in proportion to their weights. If there are
  no eligible weights, `Expanding` widgets share it equally. If those are
  also absent, all growable widgets share it equally. If none can grow,
  the trailing space stays empty.
- **Shortage** first shrinks widgets toward their normal lower bounds in
  proportion to their shrinkable space. Next the box compresses fixed gaps.
  If even the lower bounds exceed the available space, it divides the space
  proportionally among those bounds, including `Fixed` and `Minimum` items.
  Stretch has no effect on shortages. Earlier entries win equal rounding ties.
- **Across the box**, fixed items take their preferred extent up to the
  available space. Others fill the axis. Items start at the top of a
  horizontal box or the left of a vertical box.

#### When geometry changes

- **Widget resize.** A size-changing `set_geometry()` or `resize()` commits
  the new bounds, emits `geometry_changed`, then delivers Move and Resize
  events in that order for the changed components. Handlers can see the new
  host bounds and the previous child bounds. After callbacks, the widget
  looks up its current layout, arranges locally shown children and affected
  resized descendants synchronously, then queues damage. This works even for
  hidden or unregistered hosts and zero extents. A move alone skips arrangement.
  A manager can reassign a manually changed child on the next pass.
- **Direct layout calls.** `Layout::set_geometry(rect)` arranges only the
  installed layout at the requested rectangle clipped to the host's contents.
  Resized child containers wait for a later layout pass.
- **Deferred negotiation.** Call `update_geometry()` when a custom widget's
  intrinsic requirements change. This invalidates cached hints immediately.
  Changes to hints, margins, policies or membership coalesce before painting.
  The pass visits parent layouts before child containers, using their new
  bounds in the same pass. Hidden or unregistered trees retain work until
  shown and registered. A changed label requests negotiation if either hint
  changes. Equal hints, alignment changes and elision changes need only repaint.
- **Deferred painting.** A stable resize makes geometry available on return.
  Painting waits for the frame task. If a callback invalidates an allocation
  in progress, the framework stops stale assignments and defers presentation
  until a coherent pass completes.

#### Extending a layout

A stateful subclass passes one heap block derived from `priv::LayoutPrivate`
or `priv::BoxLayoutPrivate` to the corresponding protected constructor. The
SDK provides these types in `<jb/tui/layout_priv.hpp>` and
`<jb/tui/box_layout_priv.hpp>`. Initialize the box orientation in the block
before passing it to `BoxLayout`. The base object owns the block.

For a custom `Layout`, implement `compute_size_hints()` and `arrange()`.
The public wrappers handle paired hint caching, clipping and reentrancy.
Measure without changing the tree or pumping events. Snapshot the handles
from `registered_widgets()`, use `measure_widget()` to skip excluded items
and stop on an aborted measurement. Plan the assignments before calling
`apply_widget_geometry()` and stop if it returns false. Call `invalidate()`
when your own layout inputs change.

#### Measuring and painting text

The text APIs in `<jb/tui/text.hpp>` and `Painter::draw_text()` share a UTF-8
scanner. It strips terminal sequences (including color commands) and other
forbidden controls and replaces malformed bytes and unsupported glyphs with
U+FFFD.

- `TextSanitizer::sanitize_for_display()` returns an owned string. It keeps
  tabs and line feeds and converts CRLF and lone CR to LF. Always pass the
  result through the painter for display.
- `TextMetrics::width()` measures the first line in terminal columns, stopping
  at CR or LF outside a skipped sequence. Tabs advance to the next multiple
  of eight. For example, `TextMetrics::width("\tb", 5)` returns four columns,
  three for the tab and one for the letter.
- `TextMetrics::elided_text()` keeps whole display units, including expanded
  tabs. Left, middle and right elision mark omitted text with `…` by default.
  Custom markers follow the same first-line and sanitization rules as the
  text. `ElideNone` keeps the longest fitting prefix without a marker.
- Point drawing uses the local x coordinate for tab stops and clips each
  tab as a unit. Rectangle drawing expands tabs from the rectangle's local
  x coordinate before elision and alignment. The resulting spaces can clip
  individually. Negative origins use zero for tab calculations only.
  Clipping preserves placement within the original rectangle. Both overloads
  use the painter's current style and leave unused space unfilled.

A printable base and immediately following U+0300–U+036F combining marks
stay together. A two-column glyph such as `界` needs both cells to be visible.
The scanner does not implement full grapheme segmentation or emoji shaping.
Outside the fixed widths, glyph support and width depend on the platform's
`wcwidth()` and the active `LC_CTYPE`. Select a UTF-8 locale for broader
character support.

#### Painting a custom widget

```cpp
#include <jb/core/event_loop_types.hpp>
#include <jb/tui/application.hpp>
#include <jb/tui/events.hpp>
#include <jb/tui/painter.hpp>
#include <jb/tui/widget.hpp>

class Border final : public jb::tui::Widget {
public:
    using Widget::Widget;

protected:
    void paint_event(jb::tui::PaintEvent& event) override
    {
        event.painter().draw_box(rect());
    }
};

int main()
{
    jb::tui::Application app{0, nullptr};
    jb::tui::Widget root;
    root.set_geometry({.x = 2, .y = 1, .width = 30, .height = 10});

    auto* child = new Border{&root};
    child->set_geometry({.x = 3, .y = 2, .width = 8, .height = 4});
    if (!child->show() || !root.show()) {
        return 1;
    }

    // Paint the frame requested by show().
    if (app.process_events(jb::core::EventFlag::Tasks) == jb::core::ProcessEventsResult::Failed) {
        return 1;
    }

    child->update();
    return app.process_events(jb::core::EventFlag::Tasks) == jb::core::ProcessEventsResult::Failed ? 1 : 0;
}
```

#### Widget lifetime and events

- **Ownership.** A parent owns its heap-allocated children. Use `set_parent()` to
  move a widget between parents or detach it. The application borrows its main
  widget. Showing an ordinary root registers it and fails if another root is
  registered. Call `hide()` to change visibility and `set_main_widget(nullptr)`
  to release registration.
- **Geometry.** `<jb/tui/geometry.hpp>` defines signed terminal-cell `Point`,
  `Size`, `Rect`, and `Margins` values. `geometry()` is parent-relative and
  `rect()` starts at the widget's local origin. `screen_rect()` adds ancestor
  offsets and saturates the final coordinates at `int` limits.
- **Visibility.** Widgets start hidden. `visible()` reports the local flag and
  `is_visible_to_root()` checks the entire ancestor chain. `visible_changed`
  reports local changes. Within each effective visibility transition, Show
  events reach parents before descendants and Hide events reach descendants
  before parents. A synchronous `visible_changed` slot or event handler can
  start a separate transition whose notifications interleave with the first.
  For example, a slot that shows a hidden child while its parent is being
  shown can deliver the child's Show event first. Use `is_visible_to_root()`
  to check the current effective visibility.
- **Events.** Include `<jb/tui/events.hpp>` to access the notification types
  from the protected widget handlers. Keep the executing widget or layout
  and its owning ancestors alive until synchronous dispatch returns. A nested
  event pump can process `delete_later()` while the callback is still running.
  Schedule deletion only when it will occur after the outer dispatch returns.
- **Painting.** A `PaintEvent` lends its painter to the widget for the duration
  of `paint_event()`. Draw in widget-local coordinates. The painter clips to
  the widget, its ancestors, and the viewport. For example, `draw_box(rect())`
  keeps the border anchored to the widget even when only part of it is visible.
  `event.rect()` gives that visible portion in the same local coordinates.
- **Repainting.** Call `update()` for the whole widget or `update(local_rect)`
  for a region. A request that intersects the visible part of the main widget
  tree schedules a frame on the application thread. Multiple requests coalesce.
  A request during painting schedules a later pass. A headless test can drive
  each pass with `process_events(jb::core::EventFlag::Tasks)`, as above.
  In a running application, `app.exec()` drives the Core event loop.

## Operational paths

Operational defaults use separate absolute cache variables:

| Variable | Default | Application path |
| --- | --- | --- |
| `JB_JOBU_SYSCONFDIR` | `${CMAKE_INSTALL_PREFIX}/etc` | `jobud.ini` |
| `JB_JOBU_STATEDIR` | `${CMAKE_INSTALL_PREFIX}/var/lib` | `jobu.sqlite3` |
| `JB_JOBU_RUNDIR` | `${CMAKE_INSTALL_PREFIX}/var/run` | `jobud.sock` |

These values are shared by daemon/client defaults and the generated sample.
Changing `cmake --install --prefix` moves installation destinations, including
the sample in the data directory; it does not rewrite compiled operational
defaults or the paths inside that sample. Reconfiguring an existing build with
a different prefix retains initialized operational cache values. Use a fresh
build or explicitly reset all three `JB_JOBU_*DIR` variables.

A selected Linux `system` profile requires `/usr` and initializes fresh operational
cache values to `/etc/jobu`, `/var/lib/jobu` and `/run/jobu`, rejecting conflicts.
The `custom` profile generates a matching unit without systemd directory
directives; the default `none` preserves the generic path defaults. A private
foreground deployment can use a short writable prefix and the installed normal
layout. For custom Linux paths, provision protected parents and ensure both
leaf directories belong to the final daemon user. The state directory requires
`0700`. For a private socket, jobud creates a missing runtime directory at
`0700` and accepts an existing one at `0700` or `0750`. A group socket requires
a `0750` runtime directory with matching group ownership and group traversal
through its ancestors. Do not use raw database/socket paths in shared `/tmp`.
See the [systemd group setup](services/systemd.md#administrative-socket-group).

The sample documents every startup directive and daemon-default attribute.
Optional account/proxy/CA settings and attribute overrides are commented out.
Attribute duration values are JSON integer milliseconds; JSON strings use an
outer INI single-quote wrapper, for example `defaults.retry.mode = '"reschedule"'`.
There are no inline comments or environment substitutions. Run
`jobud --check-config --config /absolute/protected/jobud.ini` under the intended
identity before startup. Check mode performs validation without creating daemon
resources; successful validation does not prove later resource access succeeds.

Use [the CLI guide](jobuctl.md) for shared default endpoint behavior and explicit
`--socket` overrides, and [the client guide](cpp-client.md) for borrowed lifetimes
and the caller-supplied endpoint. For account/configuration setup, system/custom
unit placement, administrative socket groups, deliberate activation, bounded RPC
readiness and shutdown, see [the systemd setup guide](services/systemd.md).
Installed Runtime files carry it at `<data-directory>/jobu/services/README.md` and
the probe at `wait-ready.sh`. The system profile stages a vendor unit; installation
never reloads, enables, starts or restarts it. The native Stage 9.26 Linux gate
established managed-service behavior in its recorded Ubuntu/systemd environment;
unit syntax alone is not deployment evidence. Use the [configuration reference](configuration.md),
[operations guide](operations.md) and [observability guide](observability.md)
for ongoing administration. On macOS, use the ordinary-user
[developer installation](#macos-developer-installation) and foreground workflow;
Linux service and security acceptance does not establish macOS deployment support.
