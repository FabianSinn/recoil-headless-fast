# recoil-headless-fast

**A faster headless Recoil engine for training RTS bots: about 2× faster per game, about 5× more games per hour when you run several in parallel, and episode resets in 0.3 s instead of 5.5 s.**

Built on Recoil `macos/release-2026.09.03` and tested with Zero-K on an Apple M3 Pro. The gameplay is unchanged. The final optimization stage was checked tick by tick against the previous engine (see "Is it still the same game?").

## Why it exists

Reinforcement learning on an RTS needs thousands of games. The stock `spring-headless` is built for correctness and online multiplayer, so it spends time on things a training run doesn't need: cosmetic effects, cross-platform floating point, several threads per game, and a full reboot of the game on every episode. This fork removes that overhead and keeps the gameplay.

## What you get

| | Stock `spring-headless` | `recoil-headless-fast` | Gain |
| --- | :---: | :---: | :---: |
| Time to start a new episode | 5.5 s | **0.3 s** | **18× faster** |
| One game, full combat (sim frames/sec) | 1,943 | 2,884 after step 1, roughly double stock after all steps | **~2×** |
| 4 games in parallel (total sim frames/sec) | 1,529 | 7,680 after step 1, higher after later steps | **5×+** |
| 8 games in parallel, 5-minute episodes | not measured | 20,921 (697× real time) | |

The parallel rows are where the stock engine hurts most: it starts several threads per game, and they fight each other when you run many games at once.

## Where the speed comes from

Each step was measured on its own against the step before it.

| Step | What it does | Measured gain |
| --- | --- | :---: |
| 1. One thread per game | Games stop competing for cores, so N games scale to N cores | 1.5× (1 game), 5× (4 games) |
| 2. Fork server | New episodes are `fork()`ed from a warm process instead of rebooting the game | 18× faster resets |
| 3. Clang ThinLTO + profile-guided optimization | Better compiled code than the old GCC build | +14% to +39% |
| 4. LuaJIT 2.1 (interpreter mode) and trimmed cosmetic scripts | Faster Lua, and skips scripts that only draw effects | +8% to +9% |
| 5. Bit-exact C++ sim optimizations | Faster line-of-sight, pathfinding grid updates, unit animation and rules lookups | +9% to +13% (one game), +13% to +20% (AI vs AI) |
| 6. Bit-exact startup & archive loading | Faster `.sdd` scanning/mounting, no unused texture pools or dead startup SHA-512/sleeps | 1.67× faster cold boot, 1.94× faster fork-server warm-up |

## Is it still the same game?

For step 5, yes, and it was checked. I replayed an identical recorded game on the old and new engine and hashed every unit's id, position and health plus both economies every 300 frames (10 seconds of game time). The hashes matched on both maps tested:

| Map | Length checked | Result |
| --- | --- | --- |
| TitanDuel_V3 (45 vs 40 units fighting) | 9,600 frames (5.3 min) | identical |
| Onyx Cauldron 2.2.2 (26 vs 25 units fighting) | 6,000 frames (3.3 min) | identical |

An 18,000-frame game also ran with no crashes and no Lua errors, and the AZKI integration tests (9 of 9) pass on it.

Caveats, so you can judge for yourself:
- Steps 1 to 4 were validated by running full games, not by the hash test, which came later.
- The stock engine is not perfectly repeatable late in a game (rare differences showed up after about 9,900 frames), so the hash check covers the first minutes of combat, not the whole game.
- The fork turns off sync checking and uses hardware math, so **it is for local training and evaluation, not for online multiplayer.**
- Speed numbers come from one machine (M3 Pro) with other jobs running in the background, so expect about ±10% noise.

## A result worth knowing: LuaJIT's JIT is slower here

LuaJIT's trace compiler (`HEADLESS_FAST_LUAJIT_JIT=1`) was about **15% slower** than its plain interpreter on Zero-K, even after removing the obvious blockers. Zero-K's Lua calls into the engine constantly, which keeps knocking the compiled traces out. The default is therefore `0` (interpreter). If you try LuaJIT on your own game, measure it first.

## Useful beyond training bots?

Several patches are not specific to headless use and could help normal games and AIs too: the line-of-sight loop, the pathfinding grid update, unit animation ticking, and removing a `dynamic_cast` in the AI shield callback. They are listed below as upstreamable. Anything involving threads, the fork server, cosmetic scripts or hardware math is for local training only.

## What's different from stock

| Area | Stock | This fork |
| --- | --- | --- |
| Threads | Several per game | One per game |
| Episode reset | Full reboot | `fork()` from a warm server |
| Lua | Lua 5.1 | LuaJIT 2.1, interpreter mode |
| Floating point | Software math for cross-platform sync | Hardware math (local only) |
| Compiler | GCC, no LTO | Clang ThinLTO + PGO |
| Cosmetic scripts | All run | Skipped when they don't affect gameplay |
| Sim hot paths | Stock | Faster line-of-sight, pathing grid, unit animation, rules params |

Everything is behind `#ifdef HEADLESS_FAST`, so a normal build is unaffected.

---

## 1. Summary of Changes

### A. Sync-Safe / Upstreamable to Recoil (Benefits Regular Games & Skirmish AIs)

- **QTPFS `NodeLayer::Update` + `CMoveMath::FillRectSpeedMods`** (`rts/Sim/Path/QTPFS/NodeLayer.cpp`, `rts/Sim/MoveTypes/MoveMath/MoveMath.{h,cpp}`)
  - Builds a 64-bit `rowMask[64]` for `BLOCK_STRUCTURE` on incremental `16×16` updates (replacing nested byte loops with bitmask tests) and extends the `FillRectSpeedMods` fast path to frame-0 `isInitialUpdate` map initialization.
  - Hoists map pointers and switches on `moveDef.speedModClass` once per rectangle in `FillRectSpeedMods`.
  - Pre-resizes `results` in `FloodFillRangeIsBlocked` to avoid per-square `emplace_back` capacity checks.
  - Result: **`-48%`** leaf samples in `QTPFS::NodeLayer::Update` (`82 → 43`) and faster QTPFS startup.
- **Fast `.sdd` Directory Enumeration & Mounting** (`rts/System/FileSystem/FileSystem.cpp`, `rts/System/FileSystem/Archives/DirArchive.cpp`, `rts/System/FileSystem/VFSHandler.cpp`)
  - Adds a POSIX `opendir`/`readdir` fast path using `dirent::d_type` when `FileSystem::FindFiles` is called with wildcard `"*"` (`".*"`), avoiding `std::regex_match`, `std::filesystem::path::lexically_relative`, and redundant `stat()` syscalls on every file.
  - Pre-reserves `files` / `lcNameIndex` and skips redundant per-file `LocateFile()` checks in `CDirArchive` when the archive path is already absolute.
  - Skips computing the unused `FileData::size` field via `ar->FileSize(fid)` in `CVFSHandler::AddArchive` (avoids ~15,000 extra `stat()` syscalls when mounting an unpacked game `.sdd`).
  - Result: mounting Zero-K `.sdd` dropped **`387 ms → 19 ms`** (`20.8×` faster), and cold `ArchiveScanner::ScanAllDirs` dropped **`203 ms → 58 ms`**.
- **Dead SHA-512 Checksum Removal in `QTPFS::PathManager::Load`** (`rts/Sim/Path/QTPFS/PathManager.cpp`)
  - Skips computing unused `mapCheckSum` / `modCheckSum` SHA-512 digests over all archive files (their only consumer was commented out upstream).
- **`CLosHandler::Update` + `CLosMap`** (`rts/Sim/Misc/LosHandler.{h,cpp}`, `rts/Sim/Misc/LosMap.cpp`)
  - Template-specializes `ILosType::UpdateUnitsFast<TYPE>` with compile-time `sightOnly` / `isRaycast` flags and a fast reject path when `unit->los[TYPE] == nullptr` and `radius <= 0`.
  - **Pitfall fixed:** `CLosHandler::Init()` assigns `losTypes[4] = &seismic` and `losTypes[5] = &jammer`, which is swapped relative to `enum LosType` (`LOS_TYPE_JAMMER = 4`, `LOS_TYPE_SEISMIC = 5`). Always dispatch on `lt->type`, **not** the array index `idx`.
  - Hoists `rect` coordinates outside `CheckOverlap` in `UpdateHeightMapSynced` with an empty-cache early return.
  - Combines `(angle, bonus = LOS_BONUS_HEIGHT * invR)` in `RaycastPrecalc` (eliminates duplicate `isqrtTableLookup` in `CastLos`, preserving exact `(dh + LOS_BONUS_HEIGHT) * invR` float math) and scans `losRaySquares` in 8-byte `uint64_t` chunks for RLE emission.
  - Result: **`-77%`** leaf samples in `CLosHandler::Update` (`86 → 0` in `CLosHandler::Update`, `20` total in `UpdateUnitsFast<0/1>`).
- **`CUnitScript::TickAllAnims`** (`rts/Sim/Units/Scripts/UnitScript.cpp`)
  - Uses order-preserving `std::remove_if` compaction so `anims` stays sorted across frames.
  - Skips sorting when `std::is_sorted`, uses insertion sort for `<= 24` anims, and replaces `std::invoke` function-pointer table dispatch with an inlineable `switch (ai.animType)`.
  - Result: `std::__introsort(... TickAllAnims ...)` dropped `22 → 0`.
- **Shield Callback Fast Path** (`rts/ExternalAI/SSkirmishAICallbackImpl.cpp`)
  - Replaces `dynamic_cast<const CPlasmaRepulser*>(unit->weapons[weaponId])` with `w != nullptr && w->weaponDef->isShield` + `static_cast` in `skirmishAiCallback_Unit_Weapon_getShieldPower`.
  - Result: `__dynamic_cast` and `getShieldPower` leaf samples dropped to `0`.
- **Lazy `LocalModelPiece::modelSpaceMat` & Zero-Rotation `ComposeTransform`** (`rts/Rendering/Models/LocalModelPiece.{hpp,cpp}`, `rts/Rendering/Models/3DModelPiece.cpp`)
  - Defers `modelSpaceTra.ToMatrix()` until `GetModelSpaceMatrix()` is actually called (99% of headless callers only read `modelSpaceTra`).
  - Fast-paths `r == ZeroVector` in `S3DModelPiece::ComposeTransform`.
- **Interned SoA `LuaRulesParams::FastParams`** (`rts/Lua/LuaRulesParams.{h,cpp}`, `rts/Lua/LuaHandleSynced.h`, `rts/Lua/LuaSyncedRead.cpp`, `rts/Lua/LuaSyncedCtrl.cpp`, `rts/Game/UI/SelectionKeyHandler.cpp`)
  - Replaces per-unit `emilib::HashMap<std::string, Param>` and temporary `std::string` allocations with a namespace-scope open-addressed key interner (`std::deque<std::string>` + power-of-two `uint32_t` slots) and per-object SoA `keys`/`values` vectors, plus single-pass `FindCStr`.
  - Result: `skirmishAiCallback_Unit_getRulesParamFloat` dropped **`-38%`** (`29 → 18` leaf samples).
  - *Note for upstreaming:* this branch marks `FastParams::{keys,values}` as `CR_IGNORED` for headless RL. Upstreaming to mainline Recoil would add proper `creg` save/load serialization.

### B. RL / Headless-Only Optimizations

- **Fork Server & Clean Exit Hook** (`rts/System/ForkServer.{h,cpp}`, `rts/Game/Game.cpp`, `rts/Game/PreGame.cpp`)
  - Fast episode spawning via `SPRING_FORK_SERVER_DIR` and deterministic clean shutdown at `SPRING_HEADLESS_EXIT_FRAME` (enables reliable LLVM PGO `.profraw` flushing).
- **Native Hardware Math + ThinLTO + PGO** (`patches/streflop_headless_fast.patch`, `CMakeLists.txt`)
  - Routes `math::` helpers in `streflop_cond.h` to hardware `std::` math under `HEADLESS_FAST`, paired with `-mcpu=native -ffp-contract=fast`, Apple Clang `-flto=thin`, and LLVM PGO.
- **LuaJIT 2.1 Drop-in + Fast Alloc Accounting** (`rts/lib/lua/CMakeLists.txt`, `rts/lib/lua/include/LuaUser.cpp`, `rts/Lua/LuaMemPool.cpp`, `rts/Lua/LuaHandleSynced.cpp`)
  - Replaces `SyncedPairs`/`SyncedNext` C wrapper with native LuaJIT `pairs`/`next` (opt back in via `HEADLESS_FAST_SYNCED_NEXT=1`).
  - Replaces 6 seq_cst atomics per Lua alloc/free in `spring_lua_alloc` with a single `memory_order_relaxed` `fetch_add`/`fetch_sub` preserving `MAX_ALLOC_BYTES` and `spring_lua_alloc_skip_gc()`.
  - Skips unused `isAllocInternal`/`allocStats` tracking and fallback `memset` in `LuaMemPool`.
- **Headless Startup Trimming** (`rts/Rendering/Textures/Bitmap.cpp`, `rts/Rendering/Models/IModelParser.cpp`, `rts/Rendering/Textures/3DOTextureHandler.cpp`, `rts/Rendering/Env/Particles/ProjectileDrawer.cpp`, `rts/Sim/Path/QTPFS/PathManager.cpp`, `rts/System/FileSystem/ArchiveScanner.cpp`)
  - Routes `ITexMemPool::Init` to `TexNoMemPool` (`size = 0`) instead of allocating a 512 MB texture pool.
  - Registers the 5 hardcoded Assimp whitelist extensions directly in `RegisterModelFormats` without constructing `Assimp::Importer`.
  - Stubs `C3DOTextureHandler::Init` and `CProjectileDrawer::Init` in headless mode (keeping `LoadWeaponTextures()` intact for weapon explosion generator IDs), eliminating 128 MB atlas buffers and all 16 missing-BMP startup errors.
  - Runs `QTPFS::PathManager::Load()` directly on the main thread instead of via `PMLoadScreen`'s 50 ms `sleep_for` polling loop.
  - Allows `CArchiveScanner::ReadCache()` to fall back to a shared `ArchiveCache22.lua` in read-only data directories (or `HEADLESS_FAST_ARCHIVE_CACHE`) and skips rewriting unchanged caches to fresh temp work directories (`ScanAllDirs`: `203 ms → 1 ms`).
- **Verified-Safe Zero-K Cosmetic/Telemetry Gadget Skipping** (`rts/Lua/LuaVFS.cpp`, `rts/Lua/LuaHandleSynced.cpp`)
  - Controlled by `HEADLESS_FAST_STRIP_COSMETICS` (default on; set `0` to disable).
  - **Tier-2 additions:** `dbg_command_checker.lua`, `unit_retexture_custom_param.lua`, `lups_cloak_fx.lua`, `lups_wrapper.lua`, `map_texture_generator_generic.lua`, `api_widget_events.lua`, `terrain_texture_handler.lua`, and `endgame_graphs.lua`.
  - **Important safety notes for anyone adapting this list:**
    - **DO NOT skip `lups_shield.lua`**: it sets `shieldHitFrame`, which `unit_shield_charge.lua` reads for gameplay shield recharge delay.
    - **Skipping `terrain_texture_handler.lua` requires stubs**: `unit_terraform.lua` calls `GG.TerrainTexture.UpdateAll` and `GG.Terrain_Texture_changeBlockList` without nil-guards, so `ApplyHeadlessStripCosmetics` installs no-op stubs.
    - **`endgame_graphs.lua`** is safe to skip for headless RL (`unit_mex_overdrive.lua` nil-guards `GG.EndgameGraphs`) and prevents `team->modParams` from growing with hundreds of stats-history entries.
- **Fast Synced/Unsynced Dispatch & Lua↔C Overhead Reduction** (`rts/Lua/LuaHandleSynced.cpp`, `rts/Lua/LuaUtils.cpp`, `rts/Lua/LuaHandle.cpp`, `rts/Sim/**`, `rts/Lua/LuaSyncedRead.cpp`)
  - `ApplyHeadlessFastDispatch` (controlled by `HEADLESS_FAST_FAST_DISPATCH`, default on; set `0` to disable) flattens `gadget.ghInfo` `__index` proxy metatables to plain tables and replaces hot `gadgetHandler` dispatchers (`GameFrame`, `AllowCommand`, `CommandFallback`, `AllowUnitBuildStep`, `AllowUnitCreation`, `AllowUnitTransfer`, `AllowWeaponTarget`, `AllowWeaponTargetCheck`, `AllowWeaponInterceptTarget`, `UnitCreated`/`UnitFinished`, `UnitDestroyed`, `UnitIdle`, `UnitCmdDone`, `UnitCommand`, `ProjectileCreated`, `ProjectileDestroyed`, `ShieldPreDamaged`, `UnitPreDamaged`, `UnitDamaged`) with `tracy`-free reverse numeric loops.
  - Statically caches `SpringVersion` in `LuaUtils::IsEngineMinVersion` instead of re-parsing version strings on every call, and skips the redundant `104.0.1431` check inside `AllowCommand`.
  - Batches `spring_gettime()` deadline checks every 4 GC step iterations inside `CLuaHandle::CollectGarbage`.
  - Replaces hot `dynamic_cast` RTTI walks in `LuaUnitScript`, `WeaponProjectile`, and `LuaSyncedRead` with lightweight O(1) virtual type predicates (`IsLuaUnitScript`, `IsSolidObject`, `IsWeaponProjectile`, `IsBuilder`, `IsFactory`, `IsMobileCAI`, `IsFactoryCAI`, `IsHoverAirMoveType`, `IsStrafeAirMoveType`).

---

## 2. Benchmarks & Empirical Findings (Apple Silicon ARM64, Zero-K)

### Tier-2 vs Tier-1 Baseline (`HEADLESS_FAST_LUAJIT_JIT=0`, max 2 concurrent procs)

Measured with `FixedRNGSeed=42`, fixed `GameID`, and identical recorded command streams, reporting exact child CPU time (`ru_utime + ru_stime`) and wall-clock FPS:

| Workload | Rounds | Baseline Median | Tier-2 Median | CPU Gain | Wall FPS Gain |
| --- | :---: | --- | --- | :---: | :---: |
| **SelfPlay Exact-Replay `18k`** (`TitanDuel_V3`) | 5 | `7.74s` cpu (`2,394` wFPS) | `7.10s` cpu (`2,720` wFPS) | **`+9.0%`** | **`+13.6%`** |
| **CircuitAI-fast vs CircuitAI-fast `24k`** (`Onyx Cauldron 2.2.2`) | 3 | `13.92s` cpu (`1,290` wFPS) | `12.33s` cpu (`1,544` wFPS) | **`+12.8%`** | **`+19.7%`** |
| **RL vs CircuitAI-fast `18k`** (`TitanDuel_V3`, frame-normalized)* | 3 | `0.429 s/1k` cpu | `0.417 s/1k` cpu | **`+2.9%`** | — |

*\*Workload C matches ended at different frame counts (`14.1k–18k`).*

### Dispatch + RTTI + GC Pass vs Tier-2 (`HEADLESS_FAST_LUAJIT_JIT=0`, 5 sequential AB/BA pairs)

| Workload | Pairs | Tier-2 Median | New Median | CPU Gain | Wall FPS Gain |
| --- | :---: | --- | --- | :---: | :---: |
| **SelfPlay Exact-Replay `20.2k`** (`TitanDuel_V3`, midgame combat) | 5 | `8.72s` cpu (`1,700` wFPS) | `8.25s` cpu (`1,815` wFPS) | **`+5.7%` raw (`+8.1%` paired)** | **`+6.3%` paired** |
| **CircuitAI-fast vs CircuitAI-fast `24k`** (`Onyx Cauldron 2.2.2`) | 5 | `11.18s` cpu (`1,226` wFPS) | `11.30s` cpu (`1,411` wFPS) | **`+8.3%` paired** | **`+16.1%` paired** |
| **SelfPlay Exact-Replay `9.6k`** (`TitanDuel_V3`, opening macro) | 5 | `4.62s` cpu (`1,534` wFPS) | `4.56s` cpu (`1,802` wFPS) | **`+0.02%` paired** | **`+10.1%` paired** |

*(Early macro openings see minimal gain because command/combat gadget call-ins are still sparse; mid/late combat sees +6% to +8% lower simulation CPU.)*

### Cold Startup & ForkServer Warm-Up (`TitanDuel_V3`, Zero-K, 5 interleaved rounds)

| Metric | Prior `HEADLESS_FAST` | With Startup Patches | Gain |
| --- | :---: | :---: | :---: |
| **Engine cold boot** (`t=0 → GameID`, no cache) | `1,888 ms` | **`1,128 ms`** | **`1.67×` (-761 ms)** |
| **Total Python cold `reset()`** (no cache / cached min) | `2,176 ms` (`2,026 ms` min) | **`1,413 ms`** (`1,268 ms` min) | **`1.54×` (-764 ms)** |
| `CArchiveScanner::ScanAllDirs` (cold / shared cache) | `203 ms` | **`58 ms` / `1 ms`** | **`3.5×` / `203×`** |
| `SpringVFS::AddArchive` (`Zero-K` `.sdd`) | `387 ms` | **`19 ms`** | **`20.8×` (-369 ms)** |
| `QTPFS::PathManager::Load` | `215 ms` | **`155 ms`** | **`-60 ms`** |
| `BMP::Load` / `groundFX` startup errors | `16` | **`0`** | clean log |
| **`RecoilForkServer` warm-up** (no cache / shared cache) | `1,833 ms` | **`1,092 ms` / `944 ms`** | **`1.68×` / `1.94×`** |
| **`RecoilForkServer` warm `reset()`** (vs CircuitAI) | `279 ms` | **`239 ms`** | **`-41 ms` (-14.5%)** |

*Tip:* If you keep maps or game data unpacked (`.sdd`), pointing `HEADLESS_FAST_ARCHIVE_CACHE` at a pre-generated `ArchiveCache22.lua` (or placing it under `<dataDir>/cache/`) cuts `ScanAllDirs` to `1 ms` even when every worker uses a fresh temporary working directory.

### Determinism Proof

SHA-256 hash of `(frame, sorted unit id/def_id/x/z/hp, eco)` sampled every 300 frames against Tier-1 baseline:
- `TitanDuel_V3` (`9,600f`, 45v40 combat): `47c037a70c072741bc43dd99` — **EXACT MATCH**
- `Onyx Cauldron 2.2.2` (`6,000f`, 26v25 combat): `8cd485af63662ee550cc2e16` — **EXACT MATCH**
- `18,000f` `infolog.txt` audit: **0 crashes, 0 Lua errors, 0 skipped-gadget warnings**.

### Key Lesson: LuaJIT `JIT=0` Beats `JIT=1` on Zero-K Synced Lua

Even **after** removing `SyncedNext` NYI aborts, enabling LuaJIT's trace compiler (`HEADLESS_FAST_LUAJIT_JIT=1`) was **`-15.5%` slower in CPU time** than interpreter mode (`JIT=0`) across 3/3 paired exact-replay `18k` rounds (`10.98s` vs `9.28s` median CPU). Zero-K's synced Lua crosses the Lua↔C API boundary constantly (`GameFrame`, `AllowCommand`, `UnitDamaged`, `CLuaUnitScript` coroutines), causing frequent side exits (`lj_vm_exit_interp`, `lj_cont_stitch`) and trace-compilation churn. **Keep `HEADLESS_FAST_LUAJIT_JIT=0` (default)** — LuaJIT's ARM64 assembly interpreter is the sweet spot.

### Remaining Amdahl Ceiling (`sample`, 2,118 active leaf samples)

| Category | Share of Active Leaf CPU |
| --- | :---: |
| `Lua/LuaJIT/LuaAPI` (Zero-K synced gameplay Lua) | **`53.3%`** |
| `LOS/Radar` (mostly raycasting) | `11.8%` |
| `MoveTypes/QuadField` | `8.1%` |
| `Other` | `7.3%` |
| `Pathing (QTPFS)` | `5.6%` |
| `UnitScript/Pieces` | `5.0%` |
| `UnitHandler/CAI/Helper` | `4.0%` |
| `Weapons/Proj/TraceRay` | `3.3%` |
| `AI_Bridge/Callback` | `1.7%` |

Further large pure-engine gains are capped by Amdahl's law unless hot Zero-K synced Lua gadgets are trimmed or ported to C++.

---

## 3. Build Instructions (Two-Stage Apple Clang ThinLTO + PGO)

First apply the submodule patch for `streflop`:

```bash
git -C rts/lib/streflop apply ../../patches/streflop_headless_fast.patch
```

### Stage 1 — Instrumented Build

```bash
cmake -G Ninja -S . -B build-pgo-gen \
  -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_C_COMPILER=/usr/bin/clang \
  -DCMAKE_CXX_COMPILER=/usr/bin/clang++ \
  -DHEADLESS_FAST=ON \
  -DHEADLESS_FAST_LUAJIT=ON \
  -DLUAJIT_INCLUDE_DIR=/opt/homebrew/opt/luajit/include \
  -DLUAJIT_LIBRARY=/path/to/libluajit.a \
  -DSYNCCHECK=OFF -DAI_TYPES=NATIVE \
  -DBUILD_TESTS=OFF -DBUILD_DOCS=OFF -DLTO=OFF \
  -DVERSION_OVERRIDE=2026.09.03 \
  -DCMAKE_C_FLAGS="-fprofile-instr-generate" \
  -DCMAKE_CXX_FLAGS="-fprofile-instr-generate" \
  -DCMAKE_EXE_LINKER_FLAGS="-fprofile-instr-generate"

ninja -C build-pgo-gen -j4 spring-headless
```

Run representative matches with `LLVM_PROFILE_FILE=/path/to/pgo-%p.profraw` and `SPRING_HEADLESS_EXIT_FRAME=15000` (clean exit ensures `.profraw` flushes), then merge:

```bash
xcrun llvm-profdata merge -output=merged.profdata pgo-*.profraw
```

### Stage 2 — Final ThinLTO + PGO Build

```bash
cmake -G Ninja -S . -B build-tier2 \
  -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_C_COMPILER=/usr/bin/clang \
  -DCMAKE_CXX_COMPILER=/usr/bin/clang++ \
  -DHEADLESS_FAST=ON \
  -DHEADLESS_FAST_LUAJIT=ON \
  -DLUAJIT_INCLUDE_DIR=/opt/homebrew/opt/luajit/include \
  -DLUAJIT_LIBRARY=/path/to/libluajit.a \
  -DSYNCCHECK=OFF -DAI_TYPES=NATIVE \
  -DBUILD_TESTS=OFF -DBUILD_DOCS=OFF -DLTO=OFF \
  -DVERSION_OVERRIDE=2026.09.03 \
  -DCMAKE_C_FLAGS="-flto=thin -fprofile-instr-use=/path/to/merged.profdata -Wno-profile-instr-out-of-date -Wno-profile-instr-unprofiled" \
  -DCMAKE_CXX_FLAGS="-flto=thin -fprofile-instr-use=/path/to/merged.profdata -Wno-profile-instr-out-of-date -Wno-profile-instr-unprofiled" \
  -DCMAKE_EXE_LINKER_FLAGS="-flto=thin"

ninja -C build-tier2 -j4 spring-headless
```

*(Note on macOS: always `rm -f <dst>` before `cp <src> <dst>` when replacing a Mach-O executable to avoid vnode code-signing `SIGKILL -9`.)*

---

## 4. Runtime Environment Variables

| Variable | Default | Effect |
| --- | :---: | --- |
| `HEADLESS_FAST_LUAJIT_JIT` | `0` | `0` = ARM64 interpreter (recommended, faster); `1` = enable JIT trace compiler. |
| `HEADLESS_FAST_STRIP_COSMETICS` | `1` | `1` = skip verified-safe cosmetic/telemetry gadgets + stub `TerrainTexture`; `0` = load all gadgets. |
| `HEADLESS_FAST_FAST_DISPATCH` | `1` | `1` = flatten `gadget.ghInfo` proxies and bypass `tracy`/`r_ipairs`/`IsEngineMinVersion` overhead in hot `gadgetHandler` dispatchers; `0` = stock `gadgets.lua` dispatchers. |
| `HEADLESS_FAST_SYNCED_NEXT` | `0` | `1` = re-enable Recoil's `SyncedPairs`/`SyncedNext` key-type warning wrapper. |
| `SPRING_HEADLESS_EXIT_FRAME` | `0` | Cleanly sets `globalQuit = true` at the given frame (useful for PGO/benchmarks). |
| `SPRING_FORK_SERVER_DIR` | unset | Enables `ForkServer` fast-reset IPC mode when set. |
| `HEADLESS_FAST_ARCHIVE_CACHE` | unset | Optional path to a shared read-only `ArchiveCache22.lua` (otherwise searches read-only data dirs automatically). |
| `HEADLESS_FAST_NO_CACHE_WRITE` | `0` | `1` = never write `ArchiveCache22.lua` to the temp working directory. |
