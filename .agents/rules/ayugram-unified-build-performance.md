---
trigger: always_on
description: Mandatory build, zero-regression runtime performance, fast incremental Release build, architecture, and data-safety rules for AyuGramUnified (overrides upstream "Avoid building the project").
---

# AyuGramUnified — Performance & Fast Local Release Build Rules

Always follow these rules strictly on every feature update, bugfix, and build for `AyuGramUnified` (`G:\TBuild\tdesktop` → `D:\Apps\AyuGramUnified\AyuGramUnified.exe`).

## 1. Local Release Build Only (Fast Link + Native Runtime Speed)

- **Always build Release locally on `G:\TBuild`:**
  - Build command: `G:\TBuild\rebuild_release_and_deploy.bat 10` (incremental Release build via VS 18 BuildTools + `Ninja Multi-Config`, output: `G:\TBuild\tdesktop\out\Release\AyuGramUnified.exe`).
  - Reconfigure CMake ONLY when adding/removing files in `Telegram/CMakeLists.txt`: `G:\TBuild\configure_release_local.bat`.
  - Deploy-only helper: `G:\TBuild\deploy_only.bat`.
  - Do NOT trigger cloud GitHub Actions builds unless the user explicitly asks.
- **Never deploy a `Debug` build to `D:\Apps\AyuGramUnified`:**
  - Debug CRT (`/MTd`, `-D_DEBUG`, `_ITERATOR_DEBUG_LEVEL=2`) and Debug Qt6 (`Qt6Cored.lib`, HarfBuzz/FreeType Debug) cause heavy UI lag.
  - Always link against Release `Qt-6.12.0` and Release libraries in `G:\TBuild\Libraries\win64` (`/O2 /MT /DNDEBUG`).
- **Keep Release linking fast (~65s, low RAM):**
  - Always preserve `set "_LINK_=/OPT:NOREF /OPT:NOICF"` in `G:\TBuild\rebuild_release_and_deploy.bat`.
  - MSVC 19.51 `link.exe` with `/OPT:REF` + `/OPT:ICF` across 2,960+ C++20 objects spikes to ~19 GB RAM and thrashes swap for 20+ minutes. `_LINK_=/OPT:NOREF /OPT:NOICF` keeps linking at ~65s with **zero runtime performance loss** (Windows demand-paging never loads unreferenced code pages into RAM).

## 2. Zero-Blast-Radius Edits (Keep Rebuilds to 1–2 Minutes)

- **Avoid editing high-fanout headers/files:**
  - Do **NOT** edit `Telegram/Resources/langs/lang.strings` (recompiles ~470 files) or `Telegram/SourceFiles/ayu/ayu_settings.h` (recompiles ~100+ files) for new custom features.
  - Do **NOT** touch precompiled headers (`stdafx.h`) or core MTProto/TL schema files.
- **Use isolated settings & localization modules:**
  - Store custom feature toggles and per-account settings in `Telegram/SourceFiles/ayu/features/unified_settings/unified_feature_settings.{h,cpp}` (persisted to `./tdata/ayu_unified_settings.json`).
  - Use `Telegram/SourceFiles/ayu/features/unified_settings/unified_i18n.h` (`Ayu::UnifiedI18n::Tr(en, ar)`) for localized UI strings.
- **Additive, testable module layout:**
  - Place new features in dedicated folders under `Telegram/SourceFiles/ayu/features/<feature>/`.
  - Separate pure domain/state-machine logic into standalone `*_core.h` headers and verify them with fast standalone MSVC `/std:c++20 /W4 /WX` unit tests before building the full app.

## 3. Zero-Lag Runtime Performance Rules

- **Strictly Event-Driven (Zero Polling):**
  - Never use `Thread.sleep`, busy loops, or periodic `getFullUser`/`getUsers` polling loops.
  - Subscribe directly to native events (`api_updates.cpp`, `session->changes().peerUpdates`, `session->data().newItemAdded`).
- **Zero Main-Thread Blocking I/O:**
  - Keep `paintEvent`, message row renderers (`history_view_bottom_info.cpp`, `unified_dialogs_widget.cpp`, `settings_information.cpp`), and layout hooks strictly **O(1) in-memory** — never open files, run SQLite queries, decode media, or fire network calls during paint/layout.
  - Run all custom SQLite reads/writes (e.g. `./tdata/ayu_activity.db`) exclusively on a dedicated background `crl::queue` with WAL mode, composite indexes, batched writes, and retention pruning.
  - Preserve `ayu_database.cpp` SQLite PRAGMAs (`cache_size=-16000; temp_store=MEMORY; mmap_size=67108864`).
- **Zero Overhead When Disabled or Idle:**
  - Gate every feature hook with a fast cached flag check (`UnifiedSettings::Store::Instance().is*EnabledFast()`). When disabled: zero network calls, zero DB writes, zero timers.
  - Pause timers when data lists are empty or widgets are hidden (e.g. `UnifiedHub::Manager::_refreshTimer`).
- **FloodWait & Network Protection:**
  - Guard all MTP requests (`getCommonChats`, `getParticipants`, `users.getUsers`, `checkChatInvite`, `messages.search`) with in-memory TTL caching, in-flight deduplication, request staggering (`>= 180ms` for multi-term search), and `FLOOD_WAIT_X` backoff.
- **Safe Async UI & Lifecycle Cleanup:**
  - Never clear/destroy a layout synchronously inside a child button callback; coalesce UI rebuilds on `crl::on_main` with `QPointer` / `std::weak_ptr` + a `rebuildPending` flag.
  - Preserve scroll positions (`scrollTop`) and filter state across list refreshes and account switches.
  - Cancel all pending `mtpRequestId`s, timers, and Qt connections in widget `lifetime()` / `clearSession()` and shut down background queues cleanly in `Core::Application::~Application()` before `Local::finish()`.
- **Multi-Account Isolation & Strict Status Accuracy:**
  - Isolate every cache, cooldown, timer, and database record by `accountId` (`session->userId().bare`).
  - Classify a user as online strictly when `!ls.isHidden() && ls.isOnline(nowSec)` (never misclassify hidden-status users).

## 4. Safe Deployment & Repository Hygiene

- **Deploy target:** Copy **only** `G:\TBuild\tdesktop\out\Release\AyuGramUnified.exe` → `D:\Apps\AyuGramUnified\AyuGramUnified.exe`.
- **Data isolation:** Never modify `D:\Apps\AyuGramUnified\TelegramForcePortable\tdata`, official `D:\Apps\AyuGram` (`H:\AyuGram`), or `%APPDATA%\AyuGram Desktop`.
- **Process safety:** Always check `Get-Process -Name AyuGramUnified` before copying. Never force-kill a running `AyuGramUnified.exe` without user confirmation. After copying, verify `SHA256` match and `TDATA_EXISTS=True`.
- **Git hygiene:** Stage explicit file paths only; never stage `Telegram/ThirdParty/nova-safe` or temporary scratch/plugin files. Sync commits from `G:\TBuild\tdesktop` to `origin/unified-hub` and fast-forward `D:\Antigravity\Projects\AyuGramDesktop`.
