# ADR 0012: Stream window vs QML UI, Qt version policy

- Status: Accepted
- Date: 2026-12-06
- Deciders: eumarcodev
- Issue: eumarcodev/Helios-Server#219
- Related: ADR 0001, ADR 0003, ADR 0005, ADR 0006, ADR 0007, ADR 0008, ADR 0010, ADR 0011, ADR 0013, ADR 0014

## Context

The desktop app (`apps/desktop`, ADR 0001) needs a normal UI (host list, pairing, settings, profiles) and a stream view
that decodes and presents video with the lowest latency. The Android client already shows what matters: presentation
timing is measured and tuned separately from the UI (`app/src/main/java/com/limelight/binding/video/`,
`PresentRegularity`, `PyroWaveDecoderRenderer`). On the desktop the decoder output is a GPU texture (D3D11VA on Windows,
VA-API on Linux, VideoToolbox on macOS) or a PyroWave Vulkan image.

Facts checked on 2026-12-06 (Context7 for the Qt 6 documentation, web search for the release policy; the rest marked):

- `QWindow::fromWinId(WId)` wraps a native window created outside Qt so it can be re-parented with `setParent()` and
  `setTransientParent()`; Qt does not own the handle, and the wrapper must not be used to manipulate or observe the native
  window beyond re-parenting (Qt documentation, "Mixing Qt with other UI toolkits"). It returns `nullptr` where foreign
  windows are unsupported.
- `QQuickWindow::setGraphicsApi()` selects the RHI backend (for example Vulkan) and must be called before the first
  `QQuickWindow` is constructed (Qt documentation, Qt Quick scene graph renderer).
- Qt 6.12 (September 2026): the owner's decision records it as an LTS with support until 2031-09-30. The Qt
  documentation page consulted for ADR 0005 did not label 6.12 as LTS (it listed 6.8 as the most recent LTS), so the
  LTS label is to be confirmed on `doc.qt.io/qt-6/qt-releases.html`. Under Qt's LTS policy the long support is for
  commercial licensees; open-source users get only the first patch releases of an LTS and are expected to follow each
  new minor (about every 6 months). The endoflife.date tracker lists open-source support for 6.12 ending around
  2027-04-01 and 6.12.1 released 2026-11-23 (secondary source, unverified).
- Qt on Wayland: a child `QWindow` with a parent is mapped to a `wl_subsurface` of the parent's surface (qtwayland
  source `src/client/qwaylandwindow.cpp`; not stated on a doc.qt.io page). A Wayland client cannot place or stack its
  own top-level windows, and cannot embed another toolkit's window (Wayland protocol design, from general
  knowledge). Native Wayland handles are exposed through `QNativeInterface` since Qt 6.5, but the Wayland window
  interface is in the private, experimental part (`QNativeInterface::Private`).
- `QVulkanInstance::surfaceForWindow(QWindow*)` returns a `VkSurfaceKHR` for a window whose surface type is
  `QSurface::VulkanSurface` and that has `setVulkanInstance()` set (Qt documentation, `QVulkanInstance`). That
  works on Windows, X11 and Wayland without any platform-specific window code in the renderer.
- `QWindow::winId()` is documented only as the "platform id"; that it is the `HWND` on Windows is from general
  knowledge (unverified in the Qt docs).
- Unverified, to be tested in the spike of the vertical slice: stacking a Qt Quick scene above a foreign child window,
  per-pixel transparency of a `QQuickWindow` on each platform with D3D11 and Vulkan, whether a child native window can
  receive input while a Qt window overlaps it, and Qt Quick's behaviour with a swapchain it does not own.

Putting the video inside the Qt Quick scene graph would cost an extra copy per frame (decoder texture to a scene-graph
texture), and would tie presentation to the scene graph's vsync and render loop, which the stream cannot control.

## Decision

1. All desktop UI is QML / Qt Quick on Qt 6.12 or newer. Widgets must not be used. Logic lives in the Qt-free core
   (ADR 0003); QML talks to it through thin C++ view-model objects in `apps/desktop`.
2. **Latency goal (kept):** the video surface stays outside the Qt Quick scene graph. The platform renderer owns a
   D3D11 flip-model swapchain (Windows, HEVC/H.264) or a Vulkan swapchain (Linux, and PyroWave everywhere) and
   presents decoder output directly: no copy through the scene graph, and pacing is driven by the stream, not by
   Qt's render loop.
3. **Stream window, first option to evaluate:** an app-owned plain `QWindow` (not a `QQuickWindow`, no Qt rendering
   into it) is the stream window. Its native handle goes to the renderer through the facade's surface vtable (ADR
   0003): on Linux and for PyroWave as a `VkSurfaceKHR` from `QVulkanInstance::surfaceForWindow`; on Windows for
   D3D11 as the window's `HWND` (`winId()`). Qt owns the window (creation, DPI, input events, fullscreen); the
   renderer owns only the swapchain. This works on Wayland because Qt, not a foreign toolkit, creates the surface.
4. **In-stream UI:** the menu and the "Quit Session" action are QML in a `QQuickWindow` created as a **child** of the
   stream window (a `wl_subsurface` on Wayland, a child window on Windows), shown only while the menu is open. No
   second top-level window is positioned over the stream on any platform. **Always-on stats** (the HUD a user keeps
   visible while measuring) are drawn by the video renderer into its own swapchain (text and bars only, no
   interaction), so a visible HUD never puts a second surface over the video. The QML overlay never draws the HUD.
5. **One window per session, for one presenter:** the stream window is created when a session starts, after the
   presenter (D3D11 or Vulkan) is chosen from the negotiated codec, and destroyed when it ends; a window is never
   switched from one swap-chain API to the other (from general knowledge, a window that had a DXGI flip-model
   swapchain cannot reliably take a Vulkan one; unverified, and avoided by construction).
6. **Input and focus:** while streaming, the stream window has keyboard focus and receives keyboard and mouse
   through Qt events, forwarded to the core's input path; gamepads come from SDL3 (ADR 0014). While the menu overlay
   is visible it takes focus and input; closing it returns focus explicitly to the stream window.
7. **Fullscreen** is borderless fullscreen of the stream window (`QWindow::showFullScreen`); the child overlay follows
   by construction. Exclusive fullscreen is not required.
8. **Fallbacks, only if the spike fails on a platform:** (a) a native child window created by the renderer and
   wrapped with `QWindow::fromWinId` (Windows/X11 only; not possible on Wayland); (b) the whole in-stream UI drawn by
   the renderer on that platform. A separate SDL3 video window plus a transparent top-level QML overlay is rejected on
   every platform (see Alternatives).
9. **The vertical-slice spike must prove**, on the owner's PC (Windows) and on Linux under a Wayland and an X11
   session, before the slice builds on it:
   1. a D3D11 flip-model swapchain on the plain `QWindow`'s `HWND` reaches the same presentation mode as on a
      top-level window created without Qt (independent flip in fullscreen; measured with PresentMon's present-mode
      column, a tool from general knowledge), with the overlay hidden and with it visible, and the HUD on;
   2. a Vulkan swapchain from `surfaceForWindow` presents at the display rate under Wayland and X11 without tearing
      or added latency compared with a bare Vulkan window (frame-time regularity, A/B per ADR 0013);
   3. the child `QQuickWindow` overlay shows above the video on Windows, X11 and Wayland with per-pixel transparency,
      and takes and returns focus correctly;
   4. keyboard and mouse reach the stream window while the overlay is hidden; DPI change and monitor change keep the
      swapchain the right size.
   The Linux items need a Linux machine (a live session on the owner's PC, or the dual-boot laptop of ADR 0013);
   until they are run, Linux ships with the "not tested on hardware" label (ADR 0010, ADR 0013).
   If item 1 shows that a visible child overlay forces composition (losing independent flip or VRR), that is accepted
   only while the menu is open, because the HUD does not use the overlay.
10. **View-models:** presentation logic lives in the core (ADR 0003, ADR 0008); `apps/desktop` holds thin `QObject`
    adapters that turn facade state and callbacks into QML properties and signals, with no decisions of their own.
11. **Single instance:** one desktop process per user session; starting it again focuses the running instance. One
    process runs at most one stream session (moonlight-common-c globals, ADR 0003) and is the only writer of the
    config files (ADR 0011).
12. Qt version policy:
   1. Qt comes from the official Qt binaries of the newest release, installed with `aqtinstall` (CI) or the official
      installer (local), not from vcpkg (owner decision 2026-12-06, ADR 0006 decision 4). Pin the exact Qt version in
      `toolchains.json` (ADR 0006) and upgrade to each new minor within one release cycle of its availability to
      open-source users, because only the first LTS patches are available to them.
   2. The first release targets 6.12 (LTS line); we do not wait for 6.13 and we do not stay on a 6.12.x that no longer
      receives open-source patches.
   3. Qt licensing: use modules available under LGPL-3.0, linked dynamically, compatible with the GPL-3 licence of
      Selene. Modules offered only under GPL (or commercial) must be checked one by one before use, and no module may be
      used without recording its licence in the licence list of ADR 0006 (decision 6). (The licence statements are
      from general knowledge
      of Qt's licensing; unverified here, to be re-checked per module.)
   4. Overrides of Qt APIs keep Qt's names (ADR 0007).
13. Qt must not appear in `core/` or `platform/` interfaces (ADR 0003); only `apps/desktop` links Qt.
14. Exceptions: Qt is built with C++ exceptions enabled by default, but ADR 0007's ban applies to our code in
   `apps/desktop` too: it does not throw or catch, and no exception may cross the core boundary (the C facade,
   ADR 0003). Whether the `apps/desktop` targets build with exceptions disabled against Qt's headers is confirmed in
   the vertical-slice PR (ADR 0007, open questions).

## Alternatives considered

- **Qt Widgets plus `QWidget::createWindowContainer()`.** Rejected: Widgets are not the target UI; the containers have the
  same overlay limits anyway.
- **Video as a `QQuickItem` (QSGTexture, QRhi texture import).** Rejected: an extra copy per frame, presentation locked to
  the scene graph's vsync and render thread, harder latency control; it may be reconsidered only with a measurement showing
  no cost (A/B, ADR 0013).
- **Qt Multimedia `VideoOutput`.** Rejected: no control of the decoder, the swapchain or PyroWave.
- **SDL3 for all UI.** Rejected: a settings and pairing UI in SDL would be hand-written widgets; QML gives accessibility,
  text rendering and layout for free.
- **Separate SDL3 video window or foreign native child window, with the QML overlay in a second transparent
  top-level window moved with it** (the previous proposal). Rejected: on Wayland a client cannot position or stack its
  own top-levels nor embed a foreign window, so both options are dead ends on Linux, which ships (ADR 0010); on
  Windows a visible top-level overlay over the swapchain would also be shown for the HUD all the time.
- **Whole in-stream UI drawn by the video renderer (own text/UI code).** Rejected as the default: duplicates menu UI
  work per GPU API and loses accessibility; kept for the HUD only (decision 4) and as a per-platform fallback.
- **Dear ImGui overlay.** Rejected: not accessible or localisable (ADR 0011), another UI toolkit to maintain.

## Consequences

- Positive: one fewer copy and an independent presentation path; one UI toolkit; the same QML can later drive a UI on
  other desktop systems.
- Positive: one top-level window, owned by Qt, on every platform; works on Wayland by construction; the HUD never
  costs the presentation mode.
- Negative: the renderer must draw the HUD (simple text and bars) in both D3D11 and Vulkan; the menu overlay may
  force desktop composition while it is open (accepted).
- Negative: the Wayland window interface of `QNativeInterface` is private/experimental; the design avoids it by
  using `surfaceForWindow`, so a Wayland-specific handle is not needed for Vulkan.
- Cost: the spike of decision 9 (estimated 1-2 days on Windows plus 1-2 days on Linux, by the size of the four checks;
  not measured) before the vertical slice builds on it; a regular Qt upgrade every ~6 months, with its testing.
- Risk: if a platform fails items 3-4 of the spike, the in-stream menu falls back to renderer drawing on that platform
  (decision 8).

## Verification

- Presentation test: measured frame-time regularity and A/B latency (video outside versus inside the scene graph) on the
  acceptance machine (ADR 0013), alternating base/new runs.
- Spike report (decision 9) committed under `docs/spikes/` with the presentation mode recorded with the overlay hidden
  and visible and the HUD on, per platform and session type (Windows, X11, Wayland).
- Manual acceptance list per release: overlay appears and disappears, focus returns to the stream, "Quit Session" works,
  fullscreen toggle, monitor change, DPI change; on Windows the present mode with the HUD on is recorded.
- CI check that `core/` and `platform/` do not include Qt headers (ADR 0003) and that the Qt version pinned in
  `toolchains.json` is one of the supported minors.
- Licence check (ADR 0006) that every Qt module used has a recorded licence.

## Open questions

- Whether a D3D11 swapchain in a Qt-created `QWindow` reaches independent flip, and whether a child overlay costs it
  only while visible: answered by the spike (decision 9).
- Whether Qt's child `QQuickWindow` gives reliable per-pixel alpha over D3D11 and Vulkan content on Windows, X11 and
  Wayland (unverified); fallback in decision 8.
- Qt modules needed beyond Qt Quick and their licences (audio and gamepads go through SDL3 per ADR 0014, so Qt
  Multimedia is not planned).
- Test framework for the QML smoke tests (ADR 0008 proposes Qt Quick Test): settled with the desktop vertical slice.
