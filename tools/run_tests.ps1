# SPDX-License-Identifier: Apache-2.0
<#
Runs the project's tests and prints one line per test: all of them (the baseline), the ones a
change needs (-Changed), or the ones named (-Only).

The tests themselves (the folder tests\) are kept locally and are not part of the repository;
without them this script has nothing to run. See docs\development.md, "Tests", for when to run
which: only the tests relevant to it for every piece of work (-Only), the whole baseline before
every version release.

Which versions (the maintainer's rule, 2026-11-16): every run is Cinema 4D 2027 with Blender 5.2
unless told otherwise, the baseline, -Changed and -Only alike; nothing here loops over versions.
The baseline before a release is that pair. Before a major release the baseline also runs on each other
Cinema 4D version with Blender 5.2, and on each other Blender version with Cinema 4D 2027, one run
after the other (never two at once: they share the output folder, the GPU and the plugin binary):
  foreach ($y in "2024","2025","2026") { .\tools\run_tests.ps1 -C4D $y > baseline_c4d$y.txt }
  foreach ($v in "5.0","5.1","5.3") { .\tools\run_tests.ps1 -SkipBuild -Blender $v > baseline_blender$v.txt }

  .\tools\run_tests.ps1              build, bridge tests, then every Cinema 4D test (the baseline)
  .\tools\run_tests.ps1 -SkipBuild   the same without rebuilding the plugin
  .\tools\run_tests.ps1 -Only lights,materials
  .\tools\run_tests.ps1 -Changed     the tests for the files that differ from the last commit
  .\tools\run_tests.ps1 -Changed -DryRun   only print what -Changed would run, and why
  .\tools\run_tests.ps1 -Changed -Files bridge/c4d_bridge/scene/lights.py   as if only that file had changed
  .\tools\run_tests.ps1 -Alone       every Cinema 4D test in a start of its own (the old way)
  .\tools\run_tests.ps1 -FreshBlender   a Blender of its own for every final render job, as a user's Cinema 4D has
                                     (without it the render jobs of a c4dpy start share one: g_cyclesRenderKeepBlender)
  .\tools\run_tests.ps1 -Tier smoke  a short set, one check per area; -Tier versions adds the tests that know a
                                     version difference (the new baseline: unfinished, see docs\development.md)
  .\tools\run_tests.ps1 -Blender 5.0 the baseline with another supported Blender (a version from the
                                     installer's usual place, or the path of a blender.exe)
  .\tools\run_tests.ps1 -C4D 2026    the baseline in another supported Cinema 4D (a version from the
                                     installer's usual place, or the folder of an installation)
  .\tools\run_tests.ps1 -Generator "Visual Studio 17 2022" -Architecture x64   with -Toolset, handed to
                                     tools\build_plugin.ps1 for the build

-Blender decides the Blender of every test: the bridge tests start it, and the Cinema 4D tests get
it as g_cyclesRenderBlender (the window tests too). The default is Blender 5.2, the long-term
support release; the other versions get the baseline before a major release (above).
docs\development.md, "Tests", says which tests expect something different per version and why.

-C4D decides the Cinema 4D of every Cinema 4D test, and with it the plugin build: the build of
that version (tools\build_plugin.ps1 -Version <year>, build\plugin for 2027, build\plugin-<year>
for the others; without -SkipBuild only that version is built). The default is 2027; the other
versions get the baseline before a major release (above). Every start of c4dpy gets a preferences folder of its own,
one per version (%TEMP%\cyclesrender_c4d_tests\prefs_c4dpy_<year>), and the window tests a fresh
one each; a new preferences folder gets the licence method "Maxon App" (what Cinema 4D stores when
it is chosen), as c4dpy otherwise asks for it. Plugins installed into the Cinema 4D folder itself
(<installation>\plugins), other than Redshift, are left out of every start (g_moduleNegatives):
they are not under test, and one of them ended c4dpy at start on this machine. A Cinema 4D without
its Python runtime (resource\modules\python\libs) cannot run the tests at all, which is said and
counted as failed.

-Changed takes the files that differ from the last commit (git diff against HEAD, staged or
not, and new files git does not ignore) and, because tests\ is not in git, the files in tests\
changed since the last commit was made. It looks each one up in the map below ($c4dTests and
$bridgeTests, field Covers; $coreFiles; $noTests), prints which tests it chose for which file,
and runs them together with the always-run set ($alwaysRun). A file the map does not know
runs the core set ($coreSet) and is named as unmapped: add it to the map then. A change of
documents only runs nothing. -Only adds tests to what -Changed chose; without -Changed it is
the whole choice. When the full run before a release finds a fault that a selected run missed, connect
the file to the test here in the same piece of work.

OctaneRender (0.4.0): a test whose entry has the field Octane renders references with Octane, which the
runner loads from $octaneFolder beside the build, in starts of their own; on a machine without that folder, or
without Octane's module for the Cinema 4D version, such a test is "skipped: Octane not found", neither passed nor
failed (docs\development.md, "Tests"). X-Particles (0.4.0) the same way, field XParticles: from the folder
XParticles of the Cinema 4D installation under test ($xpFolder, where its installer puts it), in starts of their
own, one at a time (X-Particles checks its licence online at every start); "skipped: X-Particles not found" where
that folder is not. A test whose entry has the field Needs (a file from the repository root that is not
published and not made by the test, such as a scene made by hand) is "skipped: ... not found" while that file is
missing.

Bridge tests need only Blender. Cinema 4D tests run in c4dpy (no window) with the plugin from
build\plugin and the bridge from the repository. Tests that need the same start settings
(the g_cyclesRender... settings Cinema 4D reads once at start) share one start of c4dpy and
run one after another in a fixed order, which is printed; each starts from a known state
(tests\c4d\lib\crrun.py) and has its own result and time. A capture or dump file is one per
start and is emptied before every script. When c4dpy ends before every test of a start has
reported, the test that was running fails and the ones not yet run are run again, each alone.
The last tests, ipr_window_checks, ipr_follow_window, ipr_lights_window, ipr_navigate_window,
ipr_live_window, ipr_optimized_window, ipr_values_window, ipr_threads_window, ipr_frames_window, new_light_window, baked_files_window,
scatter_threads_window, export_blend_window,
blender_missing_window, default_engine_window and viewport_ipr_window,
need windows and start the
regular Cinema 4D for about half a minute each, with a preferences folder of their own so that the
user's preferences and layout stay untouched (and, field PrefsFiles, files put into it before the start).
ipr_navigate_window posts mouse and key messages to that Cinema 4D's IPR window from a process of its
own (tests\c4d\lib\post_input.ps1); the real mouse pointer is not moved. viewport_ipr_window captures that
Cinema 4D's windows with PrintWindow from a process of its own (tests\c4d\lib\capture_window.ps1), without input.

Details of a failed test: its JSON result is %TEMP%\cyclesrender_c4d_tests\<name>.result.json,
the output of its start <start>.txt next to it (the start is printed with each group), and it
can be run alone with -Only <name> or tests\c4d\run_c4d_test.ps1 (the command is in the test's
first comment). Preview pictures of the comparison tests are written to
%TEMP%\cyclesrender_c4d_tests\images.
#>
param(
  [switch]$SkipBuild,
  [string[]]$Only = @(),
  [switch]$Changed,
  [string[]]$Files = @(),
  [switch]$DryRun,
  [switch]$Alone,
  [string]$Blender = "5.2",
  [string]$C4D = "2027",
  # Which tests: "release" (every test, the baseline), "smoke" (a few minutes: one check per area), "versions"
  # (the smoke tier and every test that knows a version difference: for the other Cinema 4D and Blender versions).
  [ValidateSet("release", "smoke", "versions")][string]$Tier = "release",
  # The new baseline is unfinished and postponed (2026-12-02). What of it is not proven yet is off unless
  # asked for: stored reference pictures and the window tests sharing one start. Proven and on: the kept Blender.
  # Use stored reference pictures (tests\c4d\lib\refstore.py): a reference whose key is stored is read instead of
  # rendered, a new one is stored. Not proven yet (a second run that reads them never ran; the test reference_store
  # is on hold), so without this switch every reference is rendered and nothing is stored, as before.
  [switch]$StoredReferences,
  # Render every reference picture again and replace the stored one (with -Only: of those tests). Includes -StoredReferences.
  [switch]$RefreshReferences,
  # The window tests share one start of the regular Cinema 4D instead of one each. Not proven yet (nine of twelve
  # passed in one start on 2026-12-02 before Cinema 4D lost its licence), so without this switch each starts alone.
  [switch]$ShareWindowStart,
  # A Blender of its own for every final render job in c4dpy, as a user's Cinema 4D has (the old way; slower).
  [switch]$FreshBlender,
  # Handed to tools\build_plugin.ps1, whose defaults hold when they are not given.
  [string]$Generator,
  [string]$Toolset,
  [string]$Architecture
)

$repo = Resolve-Path (Join-Path $PSScriptRoot "..")
Set-Location $repo
# First of all: without the tests, a missing Blender or Cinema 4D does not matter.
if (-not (Test-Path "tests\c4d\run_c4d_test.ps1")) {
  Write-Output "The tests folder is not here: the tests are kept locally and are not part of the repository (docs\development.md, 'Tests')."
  exit 1
}
# "powershell -File" hands over "a,b" as one string.
$Only = @($Only | ForEach-Object { $_ -split "," } | ForEach-Object { $_.Trim() } | Where-Object { $_ })
$buildWith = @{}
foreach ($name in "Generator", "Toolset", "Architecture") { if ($PSBoundParameters.ContainsKey($name)) { $buildWith[$name] = $PSBoundParameters[$name] } }
# "5.3" stands for the Blender of that version in the installer's usual place.
if ($Blender -match '^\d+\.\d+$') { $Blender = "C:\Program Files\Blender Foundation\Blender $Blender\blender.exe" }
if (-not (Test-Path $Blender)) { Write-Output "-Blender: there is no $Blender"; exit 1 }
# "2026" stands for the Cinema 4D of that year in the installer's usual place; the year of an
# installation named by its folder is read from its executable.
if ($C4D -match '^\d{4}$') { $C4D = "C:\Program Files\Maxon Cinema 4D $C4D" }
$c4dExe = Join-Path $C4D "Cinema 4D.exe"
$c4dPy = Join-Path $C4D "c4dpy.exe"
if (-not (Test-Path $c4dPy) -or -not (Test-Path $c4dExe)) { Write-Output "-C4D: there is no Cinema 4D with c4dpy at $C4D"; exit 1 }
$c4dYear = [string](Get-Item $c4dExe).VersionInfo.FileMajorPart
if (@("2024", "2025", "2026", "2027") -notcontains $c4dYear) { Write-Output "-C4D: Cinema 4D $c4dYear is not supported (2024 to 2027)."; exit 1 }
$c4dVersion = "Cinema 4D " + (Get-Item $c4dExe).VersionInfo.ProductVersion
# Without Python inside Cinema 4D no test script can run (c4dpy ends at start, the harness never loads).
$c4dPython = Test-Path (Join-Path $C4D "resource\modules\python\libs")
$out = Join-Path $env:TEMP "cyclesrender_c4d_tests"
New-Item -ItemType Directory -Force $out | Out-Null
$plugins = if ($c4dYear -eq "2027") { "build\plugin\bin\Release\plugins" } else { "build\plugin-$c4dYear\bin\Release\plugins" }
# OctaneRender (0.4.0): its folder, in this one place. The tests that render against Octane (field Octane of the map) load it
# beside the build through g_additionalModulePath, in starts of their own (it costs a c4dpy start 3.6 s, measured); on a
# machine without the folder, or without Octane's module for this Cinema 4D version, they are skipped: neither passed nor failed.
$octaneFolder = "C:\Program Files\Maxon Cinema 4D 2026\Oct_2027"
$octaneThere = @(Get-ChildItem $octaneFolder -Recurse -Filter "c4doctane-$c4dYear.xdl64" -ErrorAction SilentlyContinue).Count -gt 0
# X-Particles (0.4.0): its folder in the installation under test (installed for Cinema 4D 2027 only on the maintainer's machine).
# The tests that need it (field XParticles of the map) load it beside the build through g_additionalModulePath, in starts of their
# own; elsewhere they are skipped. It is read and loaded, never written.
$xpFolder = Join-Path $C4D "XParticles"
$xpThere = Test-Path (Join-Path $xpFolder "INSYDIUM")
# The licence method "Maxon App", as Cinema 4D writes it into licensetype.prf of a preferences folder
# when it is chosen; without it c4dpy asks on its console. It holds no account data.
$licenceMethod = [byte[]](("ff 4d 41 58 4f 4e 1f 6e 65 74 2e 6d 61 78 6f 6e 2e 66 69 6c 65 69 64 2e 6c 69 63 65 6e 73 65 74 79 70 65 2e 76 32 76 01 02 ff 00 06 " +
  "75 69 6e 74 33 32 00 00 06 00 00 00") -split " " | ForEach-Object { [Convert]::ToByte($_, 16) })
function New-PrefsFolder($folder, [switch]$Fresh) {
  if ($Fresh -and (Test-Path $folder)) { Remove-Item $folder -Recurse -Force }
  New-Item -ItemType Directory -Force $folder | Out-Null
  $file = Join-Path $folder "licensetype.prf"
  if (-not (Test-Path $file)) { [IO.File]::WriteAllBytes($file, $licenceMethod) }
}
# Plugins installed into the Cinema 4D folder itself, Redshift excepted: left out of every start.
$foreignModules = @(Get-ChildItem (Join-Path $C4D "plugins") -Recurse -Filter *.xdl64 -ErrorAction SilentlyContinue |
  Where-Object { $_.FullName -notmatch '\\redshift\\' } | ForEach-Object { $_.BaseName } | Sort-Object -Unique)
$results = @()
$runWatch = [Diagnostics.Stopwatch]::StartNew()

# --- the tests and the map ----------------------------------------------------------------------
# Covers: the paths (wildcards, from the repository root) whose change this test checks. A test's
# own script is always covered. P and B are short for the plugin's source and the bridge.
$P = "plugin/cyclesrender/source/"
$R = "plugin/cyclesrender/res/"
$B = "bridge/c4d_bridge/"

# Bridge alone, no Cinema 4D.
$bridgeTests = @(
  @{ Name = "test_protocol"; Tier = "smoke"; Covers = @("${B}protocol.py", "${B}server.py", "${B}main.py") },
  @{ Name = "test_render"; Tier = "smoke"; Covers = @("${B}final/__init__.py", "${B}scene/meshes.py", "${B}scene/cameras.py", "${B}scene/lights.py") },
  @{ Name = "test_scene"; Tier = "smoke"; Covers = @("${B}scene/*", "${B}render/*") },
  @{ Name = "test_geometry"; Covers = @("${B}scene/meshes.py", "${B}scene/instancers.py", "${B}scene/objects.py", "${B}scene/pointclouds.py", "${B}scene/curves.py", "${B}scene/materials.py", "${B}scene/common.py") },
  @{ Name = "test_viewport"; Tier = "smoke"; Retry = "frames of a running viewport render, waited for with time limits"; Covers = @("${B}viewport/*") },
  @{ Name = "test_native"; OnHold = "the Cycles Native Material is on hold"; Covers = @("${B}scene/native.py") },
  @{ Name = "test_preview"; Covers = @("${B}final/preview.py") },
  @{ Name = "test_cameras"; Tier = "versions"; Covers = @("${B}scene/cameras.py") },
  @{ Name = "test_output"; Covers = @("${B}final/__init__.py", "${B}scene/objects.py", "${B}render/settings.py") },
  @{ Name = "measure_lights"; Covers = @("${B}scene/lights.py") },
  @{ Name = "test_lights"; Tier = "smoke"; Covers = @("${B}scene/lights.py") },
  @{ Name = "test_devices"; Covers = @("${B}render/devices.py", "${B}render/settings.py") },
  # Frames published at most about 30 a second, progress still right; the device reported.
  @{ Name = "test_frame_rate"; Retry = "frames per second while the view is moved every 15 ms"; Covers = @("${B}viewport/*", "${B}render/devices.py", "${B}render/settings.py", "tests/bridge/frames.py") },
  @{ Name = "test_versions"; Tier = "smoke"; Covers = @("${B}render/settings.py", "${B}scene/materials.py", "${P}videopost/render_settings_table.h", "tools/make_settings.py",
                                        "tools/make_nodes.py") },
  # The `proxy` item and `blend_info` (0.3.0): a .blend linked, instanced, moved, removed, linked anew,
  # the scene cleared, in a background and in a windowed Blender; no library left behind.
  @{ Name = "test_proxy"; Covers = @("${B}scene/proxies.py", "${B}scene/__init__.py", "${B}server.py", "tests/bridge/make_proxy_blend.py") },
  # The `compositor` item (0.3.0): effects on and off, opacity, two effects in both orders, Blender's
  # presets, the passes and the picture before the compositor, values set without another tree, removal and
  # nothing left behind, in final frames and in the viewport (which must agree), Cycles and Eevee.
  @{ Name = "test_compositor"; Tier = "versions"; Covers = @("${B}scene/compositor.py", "${B}scene/blend_effects.py", "${B}scene/__init__.py", "${B}scene/materials.py", "${B}server.py", "${B}final/__init__.py",
                                          "${B}viewport/__init__.py") },
  # The file Blender writes itself (0.3.0): exactly the passes asked for, Cryptomatte with its
  # manifest and the items' names, half and full float, the picture unchanged by it, the composite in
  # the file, the path taken literally, nothing left behind; Cycles and Eevee.
  @{ Name = "test_files"; Tier = "versions"; Covers = @("${B}final/files.py", "${B}final/__init__.py", "${B}scene/common.py", "${B}scene/objects.py", "${B}scene/instancers.py",
                                     "${B}scene/materials.py", "${B}render/settings.py", "tests/bridge/exr_info.py") },
  # A node that names an object (0.3.0): the `empty` item and a node's `object`, whatever the order of the items,
  # the empty moved alone, removed, a name not held; Cycles and Eevee.
  @{ Name = "test_node_objects"; Covers = @("${B}scene/objects.py", "${B}scene/materials.py", "${B}scene/__init__.py", "${B}scene/world.py", "${B}scene/common.py") },
  # The `lines` item (0.3.0): Line Art in a final frame and in the viewport, Cycles and Eevee, through the camera
  # object, the viewport's own view and a custom camera; colour, edges, the width in metres and in pixels, objects left
  # out, two items on one camera, removal; in the viewport the wait for the rest of a change once a computation is dear.
  @{ Name = "test_lines"; Covers = @("${B}scene/lines.py", "${B}scene/__init__.py", "${B}scene/cameras.py", "${B}server.py", "${B}viewport/__init__.py",
                                     "${B}final/__init__.py") },
  # `save_blend` (0.4.0): the session's scene as a .blend, in both modes; the session unchanged (picture, paths, the live
  # render not started over); the file in a plain Blender: names, camera, resolution, packed and copied files, renders as
  # the session; a file without a camera (`camera` false, 0.4.0); Blender writes the file, so this one also runs on the
  # other Blender versions.
  @{ Name = "test_save_blend"; Covers = @("${B}export/*", "${B}server.py", "${B}scene/lines.py", "${B}scene/__init__.py", "${B}scene/cameras.py",
                                          "${B}scene/instancers.py", "${B}scene/volumes.py", "${B}scene/materials.py", "tests/bridge/blend_check.py") },
  # The way back (0.4.0): a scene built in Blender exported as a Cycles Render Scene (.crs); the file read by a reader of
  # the test's own and compared item by item with what was put in; the items fed to the bridge's scene builders and
  # rendered against Blender's own render of the scene; the report names what the items cannot say.
  @{ Name = "test_export_crs"; Tier = "versions"; Covers = @("${B}export_crs/*", "${B}protocol.py", "${B}scene/*", "${B}render/settings.py", "${B}final/__init__.py",
                                          "tests/bridge/crs_scene.py", "tests/bridge/crs_reader.py", "tests/bridge/crs_export.py", "tests/bridge/blend_check.py") },
  # The extension's File > Export > "Cycles Render Scene (.crs)" (0.4.0): packed as the release packs it, validated,
  # installed into a throw-away user folder; registered, in the menu, the package imported only by an export; the whole
  # scene and the selection exported. What a person's Blender loads, so it runs on every Blender version.
  @{ Name = "test_export_operator"; Tier = "versions"; Covers = @("bridge/__init__.py", "bridge/blender_manifest.toml", "${B}export_crs/*",
                                          "tests/bridge/crs_operator_check.py", "tests/bridge/crs_scene.py", "tests/bridge/crs_reader.py") },
  # The extension's File > Export > "Cinema 4D (.c4d)" (0.4.0): the operator, its Preferences and the conversion's command
  # line against a stand-in program (the documented arguments, no OCIO in the child, every exit code, the result file, cancel,
  # timeout, the kept and the temporary .crs), in background and in a window (simulated events); and a real conversion by the
  # Cinema 4D under test with the build's plugin (field C4D). What a person's Blender loads, so on every Blender version.
  @{ Name = "test_export_c4d"; Tier = "versions"; C4D = $true
     Covers = @("bridge/__init__.py", "bridge/blender_manifest.toml", "${B}export_crs/*", "${P}scene/crs_loader.*", "tests/bridge/c4d_operator_check.py",
                "tests/bridge/c4d_modal_check.py", "tests/bridge/c4d_stub.py", "tests/bridge/crs_scene.py") },
  # The `splats` item (0.4.0): a Gaussian splat file (.ply, .spz, .splat, written by the test) as Blender 5.3's own splat
  # point cloud, against Blender's importer and against the file's numbers; matrix, harmonics, tint, lit, the file read once,
  # another path, removal, unreadable files; final frames and the viewport, Cycles and Eevee. Blender 5.0 to 5.2: nothing
  # built and the reply says so, so it runs on every Blender version.
  @{ Name = "test_splats"; Tier = "versions"; Covers = @("${B}scene/splats.py", "${B}scene/splat_files.py", "${B}scene/__init__.py", "${B}server.py",
                                          "tests/bridge/splat_data.py", "tests/bridge/splat_import.py") }
)

# Plugin inside Cinema 4D (c4dpy). Settings: for the start ("<file>" is a file of the start, emptied
# before each test); ExpectLog: the verdict is a line of the log; GoneAfter: the session's folder
# of baked textures, named in the result, must be gone once Cinema 4D has quit; Window: runs in the
# regular Cinema 4D, which opens and closes on screen; CleanPrefs: with a preferences folder of its own; QuitClean: the
# test fails when the start's log says that Cinema 4D crashed (also at its quit, after the result was written), or when
# it did not quit by itself.
$c4dTests = @(
  @{ Name = "session_selftest"; Tier = "smoke"; Settings = @{ g_cyclesRenderSelfTest = "4" }; ExpectLog = "Cycles Render self-test: PASSED all"
     Covers = @("${P}session/*", "${P}platform/socket*", "${P}platform/shared_memory*", "${P}platform/environment*") },
  @{ Name = "traversal"; Tier = "smoke"; Settings = @{ g_cyclesRenderDumpFile = "<file>" }
     Covers = @("${P}scene/scene_exporter.*", "${P}scene/scene_dump.*", "${P}scene/mesh_export.*") },
  @{ Name = "coords"; Tier = "smoke"; Covers = @("${P}scene/coords.*", "${P}scene/camera_export.*") },
  @{ Name = "meshes"; Tier = "smoke"; Covers = @("${P}scene/mesh_export.*", "${B}scene/meshes.py") },
  @{ Name = "cameras"; Covers = @("${P}scene/camera_export.*", "${B}scene/cameras.py") },
  @{ Name = "lights"; Tier = "smoke"; Covers = @("${P}scene/light_export.*", "${P}scene/light_falloff.*", "${B}scene/lights.py", "${P}scene/document_colors.*") },
  @{ Name = "materials"; Tier = "smoke"; Covers = @("${P}materials/material_export.*", "${P}materials/shader_translate.*", "${P}materials/node_graph.*", "${B}scene/materials.py", "${P}scene/document_colors.*") },
  @{ Name = "sky_orientation"; Covers = @("${P}scene/environment_export.*", "${B}scene/world.py", "${P}scene/document_colors.*") },
  @{ Name = "settings"; Tier = "versions"; Settings = @{ g_cyclesRenderCapture = "<file>"; g_cyclesRenderIprTest = "true" }
     Covers = @("${P}videopost/render_settings_*", "${R}description/vpcyclesrender.*", "${R}strings_en-US/description/vpcyclesrender.str", "${B}render/*", "${B}scene/world.py", "tools/make_settings.py") },
  # The render presets (0.3.0): the menu below the Device, "Custom" derived from the settings, a preset in one
  # undo step leaving the settings outside it, saved and loaded, scenes stored before presets, the generator's checks.
  @{ Name = "render_presets"; Tier = "smoke"; Covers = @("${P}videopost/render_settings_*", "${P}videopost/cycles_videopost.*", "${R}description/vpcyclesrender.*",
                                         "${R}strings_en-US/description/vpcyclesrender.str", "tools/make_settings.py") },
  @{ Name = "sequence"; FreshBlender = "it counts the Blenders a frame sequence starts and stops"; Covers = @("${P}videopost/cycles_videopost.*", "${P}scene/scene_writer.*") },
  @{ Name = "render_cancel"; Retry = "the render must stop within 2 s of the cancel"; Covers = @("${P}videopost/cycles_videopost.*", "${P}session/bridge_client.*", "${B}final/__init__.py") },
  @{ Name = "golden"; Tier = "smoke"; Covers = @("tests/scenes/*", "tests/golden/*", "${P}scene/*", "${P}materials/material_export.*", "${P}materials/shader_translate.*") },
  @{ Name = "shaders"; Tier = "versions"; Settings = @{ g_cyclesRenderIprTest = "true" }; Covers = @("${P}materials/shader_translate.*", "${P}materials/shader_layer.*", "${P}materials/node_graph.*", "${P}materials/baked_files.*", "${P}materials/material_export.*", "${P}scene/document_colors.*") },
  @{ Name = "mapping"; Covers = @("${P}materials/material_export.*", "${P}materials/shader_translate.*", "${P}scene/mesh_export.*") },
  @{ Name = "node_materials"; Settings = @{ g_cyclesRenderCapture = "<file>"; g_cyclesRenderIprTest = "true" }
     Covers = @("${P}materials/exchange_material.*", "${P}materials/redshift_material.*", "${P}materials/redshift_nodes.*", "${P}materials/node_graph.*", "${B}scene/materials.py") },
  @{ Name = "geometry"; Settings = @{ g_cyclesRenderCapture = "<file>" }
     Covers = @("${P}scene/mesh_export.*", "${P}scene/scene_exporter.*", "${P}materials/shader_translate.*", "${P}scene/document_colors.*", "${B}scene/instancers.py", "${B}scene/meshes.py") },
  @{ Name = "motion_blur"; Covers = @("${P}scene/mesh_export.*", "${P}scene/camera_export.*", "${P}videopost/*", "${B}render/settings.py", "${B}scene/objects.py") },
  @{ Name = "passes"; Covers = @("${P}scene/light_export.*", "${P}videopost/*","${B}final/__init__.py", "${B}render/settings.py", "${B}scene/objects.py", "tools/make_settings.py", "${R}description/vpcyclesrender.*") },
  @{ Name = "region"; Covers = @("${P}videopost/cycles_videopost.*", "${B}final/__init__.py") },
  # The Output tab's "Files Written by Blender" (0.3.0): the settings, a still from a saved document
  # (tokens, a relative path, Cryptomatte named as in Cinema 4D, the passes chosen for the file, the
  # picture unchanged), no file for other renders, an animation through Commandline.exe named per frame.
  @{ Name = "file_output"; Settings = @{ g_cyclesRenderLogCalls = "true" }; Covers = @("${P}videopost/file_output.*", "${P}videopost/cycles_videopost.*", "${P}videopost/render_settings_map.*",
                                      "${P}scene/scene_exporter.*", "${P}materials/material_export.*", "${R}description/vpcyclesrender.*",
                                      "${R}strings_en-US/description/vpcyclesrender.str", "tools/make_settings.py", "${B}final/*", "tests/bridge/exr_info.py") },
  # The key of a stored reference picture (the new baseline): the walk of a document the same for the same scene and different for each
  # single change, every other part of the key, the plugin's bytes with a Cycles Scatter, our video post not called by a
  # Standard render, a stored picture back to the bit.
  @{ Name = "reference_store"; OnHold = "the new baseline (T1) is postponed: its control check that a Cycles render calls our video post failed on 2026-12-02, and stored references are off unless -StoredReferences"
     Tier = "smoke"; Settings = @{ g_cyclesRenderLogCalls = "true" }
     Covers = @("tests/c4d/lib/refstore.py", "tests/c4d/lib/crtest.py", "${P}videopost/cycles_videopost.*") },
  # With a material of Cycles nodes on the Volume Loader, Builder and Redshift's Volume object (0.3.0): its Volume input
  # shades them, against the tag's Volume tab, with nothing on the input, and edited in the IPR.
  @{ Name = "volumes"; Tier = "versions"; Settings = @{ g_cyclesRenderCapture = "<file>"; g_cyclesRenderIprTest = "true" }
     Covers = @("${P}scene/volume_export.*", "${B}scene/volumes.py", "${P}tags/object_tag.*", "${P}materials/cycles_node_material.*",
                "${P}materials/material_export.*", "tests/c4d/data/volume_box.vdb") },
  @{ Name = "hair_particles"; Settings = @{ g_cyclesRenderCapture = "<file>" }
     Covers = @("${P}scene/curves_export.*", "${B}scene/curves.py", "${B}scene/pointclouds.py", "${P}scene/document_colors.*") },
  # Hair (0.3.0): the hair material's shape against the hairs Cinema 4D generates, a texture tag's material
  # for the colour, and which changes make the IPR generate a hair again.
  @{ Name = "hair"; Settings = @{ g_cyclesRenderCapture = "<file>"; g_cyclesRenderIprTest = "true" }
     Covers = @("${P}scene/curves_export.*", "${P}scene/scene_writer.*", "${B}scene/curves.py") },
  @{ Name = "visibility"; Covers = @("${P}scene/light_export.*", "${P}scene/scene_exporter.*", "${B}scene/lights.py", "${B}scene/objects.py") },
  @{ Name = "redshift"; Tier = "smoke"; Covers = @("${P}scene/light_export.*", "${P}scene/camera_export.*", "${B}scene/lights.py", "${B}scene/cameras.py") },
  @{ Name = "object_tag"; Settings = @{ g_cyclesRenderCapture = "<file>" }
     Covers = @("${P}tags/object_tag.*", "${R}description/tcyclesobject.*", "${R}strings_en-US/description/tcyclesobject.str", "${P}scene/light_export.*", "${P}scene/curves_export.*", "${B}scene/instancers.py", "${B}scene/objects.py",
                "${B}scene/lights.py") },
  @{ Name = "fire_vdb"; Covers = @("${P}scene/volume_export.*", "${B}scene/volumes.py", "${P}tags/object_tag.*") },
  @{ Name = "redshift_material"; Tier = "versions"; Settings = @{ g_cyclesRenderIprTest = "true" }
     Covers = @("${P}materials/redshift_material.*", "${P}materials/redshift_nodes.*", "${P}materials/node_graph.*", "${P}ipr/ipr_controller.*") },
  @{ Name = "redshift_nodes"; Tier = "versions"; Covers = @("${P}materials/redshift_nodes.*", "${P}materials/redshift_scene_data.*", "${P}materials/redshift_material.*", "${P}materials/node_graph.*", "${P}scene/coords.*", "${B}scene/materials.py",
                                       "${P}materials/material_export.*", "${P}materials/cycles_node_material.*", "${P}materials/redshift_lookalikes.*") },
  @{ Name = "redshift_displacement"; Covers = @("${P}materials/redshift_displacement.*", "${P}materials/redshift_material.*", "${P}scene/scene_exporter.*", "${B}scene/materials.py") },
  @{ Name = "redshift_noise"; Covers = @("${P}materials/redshift_noise.*", "${P}materials/noise_lookalike.*", "${P}materials/redshift_lookalikes.*",
                                       "${P}materials/redshift_nodes.*") },
  @{ Name = "redshift_legacy"; Covers = @("${P}materials/redshift_legacy.*", "${P}materials/redshift_material.*", "${P}materials/material_export.*",
                                        "${P}scene/redshift_ids.h", "${P}materials/baked_files.*") },
  @{ Name = "redshift_lookalikes"; Settings = @{ g_cyclesRenderIprTest = "true" }
     Covers = @("${P}materials/redshift_lookalikes.*", "${P}materials/redshift_nodes.*", "${P}materials/redshift_material.*", "${P}materials/material_export.*",
                "${P}scene/scene_exporter.*", "${B}scene/objects.py", "${B}scene/instancers.py", "${B}scene/materials.py", "${P}scene/redshift_ids.h") },
  # Data of the scene a material reads by name (0.3.0): per particle on a point cloud and on instances, per
  # MoGraph clone, an object's user data, vertex maps and vertex colours, through Redshift's user data and attribute
  # nodes and a Cycles graph's Attribute node, each next to Redshift's own render.
  @{ Name = "scene_data"; Tier = "versions"; Settings = @{ g_cyclesRenderCapture = "<file>" }
     Covers = @("${P}scene/element_data.*", "${P}materials/redshift_scene_data.*", "${P}materials/redshift_nodes.*", "${P}materials/redshift_lookalikes.*",
                "${P}materials/material_export.*", "${P}materials/cycles_node_material.*", "${P}scene/curves_export.*", "${P}scene/scene_exporter.*",
                "${B}scene/pointclouds.py", "${B}scene/instancers.py", "${B}scene/objects.py", "${B}scene/common.py") },
  # A Redshift dome light against Redshift: its map and colour, Intensity, Basic colours, no environment, and (0.3.0) its
  # ray contributions and several domes on a diffuse, a mirror and a glass ball, Cycles and Eevee.
  @{ Name = "redshift_dome"; Tier = "versions"; Covers = @("${P}scene/environment_export.*", "${P}scene/light_export.*", "${P}scene/redshift_ids.h", "${B}scene/world.py",
                                       "${P}scene/scene_exporter.*", "${P}scene/document_colors.*", "tests/c4d/lib/redshift_basic.py") },
  # Redshift's volume material, the Standard Volume (0.3.0), against Redshift: its extinction, scattering and phase, emission
  # and black body on a box of constant density, a smoke and a fire column with the parity scenes' graphs, on Redshift's Volume
  # object, a Volume Loader and a Volume Builder, Cycles and Eevee; what is not translated named.
  @{ Name = "redshift_volume"; Tier = "versions"; Settings = @{ g_cyclesRenderIprTest = "true" }
     Covers = @("${P}materials/redshift_volume.*", "${P}materials/redshift_material.*", "${P}materials/redshift_nodes.*",
                "${P}materials/redshift_scene_data.*", "${P}materials/material_export.*", "${P}scene/volume_export.*",
                "${P}scene/scene_exporter.*", "${P}scene/redshift_ids.h", "${B}scene/volumes.py", "tests/c4d/data/volume_*.vdb") },
  # Octane materials (0.4.0), against OctaneRender itself: the Octane Material's Diffuse, Glossy, Specular, Metallic and
  # Universal types and Standard Surface, the channel rule (colour, float, texture, mix, switch), RGB Spectrum, Float and Image
  # Texture (colour spaces, legacy gamma, power, invert, border modes, Transform), the texture tag's tiles and offset, OCIO and
  # Basic documents; what is not translated named. Field Octane: loads Octane (skipped where it is not installed).
  @{ Name = "octane_materials"; Octane = $true
     Covers = @("${P}materials/octane_*", "${P}scene/octane_ids.h", "${P}materials/material_export.*", "${P}scene/document_colors.*",
                "tests/c4d/lib/octane.py") },
  # Octane's shader kinds and emissions (0.4.0), against OctaneRender itself: Mix, Cosine Mix, Multiply, Add, Subtract,
  # Invert, Clamp, Comparison, the channel nodes, Color Correction, Gradient, Checks, Falloff, Transform and UVW Transform, the
  # Image Texture's border modes per direction and its invert before decoding, the references and reroutes; Blackbody and Texture
  # Emission (power per area, surface brightness, normalize, temperature, double sided, opacity) and the light they throw; what is
  # not translated named. Field Octane.
  @{ Name = "octane_nodes"; Octane = $true
     Covers = @("${P}materials/octane_*", "${P}scene/octane_ids.h", "${P}materials/material_export.*", "${P}scene/scene_exporter.*",
                "tests/c4d/lib/octane.py") },
  # Octane's Mix, Composite and Layered materials (0.4.0), against OctaneRender itself: the amount and masks (a texture's
  # red channel), slot order, nesting, the Sub Material shader of each type and both layouts, the Material Layer's types in a Layered
  # material's slots and in a material's own link (face on and on balls), the parts' emission, the Null and Shadow Catcher materials;
  # what is not translated named. Field Octane.
  @{ Name = "octane_layers"; Octane = $true
     Covers = @("${P}materials/octane_layers.*", "${P}materials/octane_material.*", "${P}materials/octane_nodes.*", "${P}scene/octane_ids.h",
                "${P}materials/material_export.*", "${P}scene/scene_exporter.*", "${B}scene/objects.py", "tests/c4d/lib/octane.py") },
  # Octane's OpenPBR and Physical Optics materials (0.4.0), against OctaneRender itself: their inputs read by pin id from the
  # dynamic node's sub-containers, OpenPBR input by input as a Principled BSDF (face on, glass and coat on balls, roughness balls on a
  # black floor, its one-sided emission in the dark), Physical Optics as a look-alike; MaterialX Surface and what else is not
  # translated named. Field Octane.
  @{ Name = "octane_openpbr"; Octane = $true
     Covers = @("${P}materials/octane_surfaces.*", "${P}materials/octane_pins.h", "${P}materials/octane_layers.*", "${P}materials/octane_material.*",
                "${P}materials/octane_nodes.*", "${P}scene/octane_ids.h", "${P}materials/material_export.*", "tests/c4d/lib/octane.py") },
  # Octane's MaterialX Surface material (0.4.0), against OctaneRender itself: its graph of MaterialX BSDF nodes (generic Octane
  # Shaders of a node type, inputs by pin id) as Blender shaders: each lobe's inputs on planes, layer, mix, add and multiply, the
  # lobes and stacks on balls each alone in its picture, the roughness (alpha) on mirror balls over a black floor, the normalmap
  # node, the MaterialX texture nodes (values, placement on 8 x 8 points a plane, the noises by their statistics), what is not
  # translated named. Field Octane.
  @{ Name = "octane_materialx"; Octane = $true
     Covers = @("${P}materials/octane_materialx.*", "${P}materials/octane_materialx_nodes.cpp", "${P}materials/octane_pins.h", "${P}materials/octane_layers.*",
                "${P}materials/octane_nodes.*", "${P}materials/octane_placement.cpp", "${P}scene/octane_ids.h", "tests/c4d/lib/octane.py") },
  # A scene whose materials came from real .mtlx files through Octane's own "Import MaterialX" (0.4.0), against OctaneRender
  # itself: which node kinds, pins and links the import made, and each material alone on a ball and on a plane; what is not
  # translated fails. The import is a menu entry with a file dialog, so the scene is made by hand and kept with the local
  # scenes: field Needs, skipped while it is missing. Field Octane.
  @{ Name = "octane_materialx_import"; Octane = $true; Needs = "internal\Test Scenes\materialx\materialx_imported.c4d"
     Covers = @("${P}materials/octane_materialx.*", "${P}materials/octane_materialx_nodes.cpp", "${P}materials/octane_pins.h", "${P}materials/octane_layers.*",
                "${P}materials/octane_nodes.*", "${P}materials/octane_placement.cpp", "${P}scene/octane_ids.h", "tests/c4d/lib/octane.py") },
  # Octane's Hair material (0.4.0), against OctaneRender itself: as Blender's Principled Hair BSDF on a mesh (albedo, roughness,
  # IOR, opacity, offset, melanin) and on Cinema 4D hair (curtains of strands, their coverage); what is not translated named.
  # Field Octane.
  @{ Name = "octane_hair"; Octane = $true
     Covers = @("${P}materials/octane_surfaces.*", "${P}materials/octane_layers.*", "${P}scene/octane_ids.h", "${P}scene/curves_export.*",
                "${B}scene/curves.py", "tests/c4d/lib/octane.py") },
  # Octane's media inside a surface (0.4.0), against OctaneRender itself: Absorption and Scattering in glass, Universal,
  # Diffuse and Null materials as a volume inside (per metre, colours, inversion, units, the step, emission), opaque types unchanged;
  # Random Walk and a dense Scattering medium as the surface's subsurface (a look-alike on balls); what is not translated named.
  # Field Octane.
  @{ Name = "octane_media"; Octane = $true
     Covers = @("${P}materials/octane_medium.cpp", "${P}materials/octane_material.*", "${P}materials/octane_layers.*", "${P}materials/octane_nodes.h",
                "${P}scene/octane_ids.h", "${P}materials/material_export.*", "tests/c4d/lib/octane.py") },
  # Octane's Displacement node (0.4.0), against OctaneRender itself: a plane lifted by height x (red channel - mid level)
  # in document units, scaled, in the Octane Material, Standard Surface and a Mix material; a step's profile; vertex displacement;
  # what is not translated named. Field Octane.
  @{ Name = "octane_displacement"; Octane = $true
     Covers = @("${P}materials/octane_emission.cpp", "${P}materials/octane_material.*", "${P}materials/octane_layers.*", "${P}materials/octane_nodes.h",
                "${P}scene/octane_ids.h", "${P}materials/material_export.*", "tests/c4d/lib/octane.py") },
  # Octane's procedural textures (0.4.0), against OctaneRender itself: Noise (five types), Turbulence, Marble, Ridged fractal
  # and the Cinema 4D noise node's 31 types as look-alikes (mean, spread and feature size per cell, the margins of redshift_noise); the
  # Sine, Triangle and Saw waves, W coordinate and Polygon side exact; Dirt and Curvature on a cube on a floor as look-alikes (profiles);
  # what is not translated named. Field Octane.
  @{ Name = "octane_procedurals"; Octane = $true
     Covers = @("${P}materials/octane_noise.cpp", "${P}materials/octane_geometry.cpp", "${P}materials/noise_lookalike.*", "${P}materials/octane_nodes.*",
                "${P}materials/octane_placement.cpp", "${P}materials/octane_color.cpp", "${P}scene/octane_ids.h", "tests/c4d/lib/octane.py") },
  # Octane's lights (0.4.0), against OctaneRender itself: a Cinema 4D light with the Octane Light tag read as Octane's light
  # (decision 51), its radiance seen per shape, size, scale, power, surface brightness, normalize, temperature, texture, "Use light
  # color", sides and visibility; the light it throws on a floor (rectangle, disc, sphere, shadows, visibility; spot, directional,
  # analytic, cylinder and cube as look-alikes); light linking through "C4D Light Linking"; a Cycles Light tag winning; what is not
  # translated named; the tag's power followed live in the IPR; the spotlight distribution's beam (0.5.0). Field Octane.
  @{ Name = "octane_lights"; Octane = $true; Settings = @{ g_cyclesRenderIprTest = "true" }
     Covers = @("${P}scene/octane_light.*", "${P}scene/octane_ids.h", "${P}scene/light_export.*", "${P}scene/light_falloff.*", "${P}lights/light_tag.*", "${P}scene/scene_exporter.*",
                "${P}materials/octane_emission.cpp", "${B}scene/lights.py", "tests/c4d/lib/octane.py") },
  # Octane's environments (0.4.0), against OctaneRender itself: the Environment tag's colour, power and texture seen and lighting,
  # an HDRI's orientation with RotX, RotY and the Sky turned, the primary and the visible environment, which environment counts,
  # Octane's default white for a scene without one, the Daylight tag as a look-alike. Field Octane.
  @{ Name = "octane_environment"; Octane = $true
     Covers = @("${P}scene/octane_environment.*", "${P}scene/environment_export.*", "${P}scene/octane_ids.h", "${P}scene/scene_exporter.*",
                "${P}materials/octane_nodes.*", "${P}materials/octane_placement.cpp", "${B}scene/world.py", "tests/c4d/lib/octane.py") },
  # Octane's Scatter (0.4.0), against OctaneRender itself: its copies read from its MoGraph data (their number and places against
  # the data, the picture against Octane's), one, two and three children, a group, the distributions, effectors, the ranges, moved,
  # in a Null, switched off, the display type, per-copy data for materials; what the data does not carry named. Field Octane.
  @{ Name = "octane_scatter"; Octane = $true; Settings = @{ g_cyclesRenderDumpFile = "<file>" }
     Covers = @("${P}scene/octane_scatter.*", "${P}scene/octane_ids.h", "${P}scene/scene_exporter.*", "${P}scene/element_data.*",
                "${B}scene/instancers.py", "tests/c4d/lib/octane.py") },
  # Octane's volume object and its Volume Medium (0.4.0), against OctaneRender itself at a fine "Volume step %": the fog volume's
  # absorption, scattering and phase, the units, the texture (Octane's, and Cinema 4D's sampled into a grid), gamma and edge feather;
  # the VDB type's units, grid mappings, scales, emission and its ramp, a file's depth seen from the side; switched off, in a Null,
  # cloned; what is not translated named. Field Octane.
  @{ Name = "octane_volume"; Octane = $true
     Covers = @("${P}scene/octane_volume.*", "${P}materials/octane_medium.cpp", "${P}materials/octane_color.cpp", "${P}scene/octane_ids.h",
                "${P}scene/volume_export.*", "${P}scene/fog_export.*", "${P}scene/scene_exporter.*", "${B}scene/volumes.py", "tests/c4d/data/volume_*.vdb",
                "tests/c4d/lib/octane.py") },
  # Octane's Gaussian Splat object (0.4.0) as a `splats` item, against OctaneRender itself on Blender 5.3: the markers of a
  # file of the test's own where Octane renders them, with each coordinate conversion and the object moved and turned; the tint
  # and intensity; the settings without a counterpart named; its numbered file sequence at several frames with each playback, an
  # offset and a missing file; on Blender 5.0 to 5.2 the console's line. Field Octane.
  @{ Name = "octane_splat"; Octane = $true; Settings = @{ g_cyclesRenderCapture = "<file>" }
     Covers = @("${P}scene/octane_splat.*", "${P}scene/splat_export.*", "${P}scene/octane_ids.h", "${P}scene/octane_notes.*", "${P}scene/scene_exporter.*",
                "${B}scene/splats.py", "${B}scene/splat_files.py", "tests/bridge/splat_data.py", "tests/c4d/lib/octane.py") },
  # What else an Octane scene has, named in the console and not translated (0.4.0): the render camera's Octane Camera tag, the
  # Object and Rest Position tags, Vectron, the ORBX Loader, Decal and Unit Volume, Octane's render settings (kernel,
  # clay, render layers, passes, AOVs), each once per render; none for a scene without them or with them switched off. Field Octane.
  @{ Name = "octane_notes"; Octane = $true
     Covers = @("${P}scene/octane_notes.*", "${P}scene/octane_ids.h", "${P}scene/octane_environment.*", "${P}scene/scene_exporter.*",
                "${P}scene/scene_writer.*", "tests/c4d/lib/octane.py") },
  # Octane's camera and object settings (0.4.0), against OctaneRender itself: the Camera tag's Imager (exposure, gamma,
  # saturation, clip to white, highlight compression, white point, vignetting; off), its thin lens's blur (two apertures, two focal
  # depths, auto focus, a hexagon, the aspect; the Universal camera's thin lens and the auto focus in the IPR, 0.5.0), the Object tag's camera and shadow visibility (gone, in the mirror, the shadow, through
  # glass, a Null above, a tag below); the Cycles tags winning, the Render Settings' switch; what is not translated named. Field Octane.
  @{ Name = "octane_camera"; Octane = $true; Settings = @{ g_cyclesRenderIprTest = "true" }
     Covers = @("${P}scene/octane_camera.*", "${P}scene/octane_ids.h", "${P}scene/imager_built.*", "${P}scene/imager_export.*",
                "${P}scene/camera_export.*", "${P}scene/scene_exporter.*", "${P}scene/octane_notes.*", "${P}scene/document_colors.h",
                "${P}videopost/render_settings_*", "tools/make_settings.py", "${B}scene/compositor.py", "${B}scene/blend_effects.py", "tests/c4d/lib/octane.py") },
  # The Octane Object tag's object settings (0.5.0), against OctaneRender itself: the light pass mask as light linking (on the
  # object, the floor, a Null above, a tag below, disabled, another pass ID), general visibility as a dissolve (the object and its
  # shadow), the instance ID through Instance Range and Instance Highlight (wrapped, negative, from a Null), the tag through Instance
  # objects and Cloners; what is not translated named. Field Octane.
  @{ Name = "octane_object"; Octane = $true
     Covers = @("${P}scene/octane_object.*", "${P}scene/octane_ids.h", "${P}scene/scene_exporter.*", "${P}scene/octane_notes.*",
                "${P}scene/octane_light.*", "${P}materials/octane_nodes.*", "${P}materials/material_export.*", "${B}scene/lights.py",
                "tests/c4d/lib/octane.py") },
  # The Octane Camera tag's post processing (0.4.0), against OctaneRender itself: bloom (power, film switch, spread's end, cutoff,
  # exposure) and glare (rays, angle) as "Lens Glare", chromatic aberration as "Lens Chromatic Aberration" (each channel across an
  # edge), the Render Settings' switch; lens flare, light beams, fog and the parts not translated named. Field Octane.
  @{ Name = "octane_post"; Octane = $true
     Covers = @("${P}scene/octane_camera.*", "${P}scene/octane_ids.h", "${P}scene/imager_built.*", "${P}scene/imager_export.*",
                "${P}scene/octane_notes.*", "${P}scene/scene_exporter.*", "${P}tags/imager_effects*", "${P}videopost/render_settings_*",
                "tools/make_settings.py", "tools/make_effects.py", "${B}scene/compositor.py", "${B}scene/blend_effects.py", "tests/c4d/lib/octane.py") },
  # What X-Particles makes as geometry (0.4.0): its generator in the four modes, sprites and the planar mesher next to the
  # Standard renderer (copies against the particles, per colour); trails as curves as sent (saved as a .blend and read in Blender:
  # count, points, radius by each thickness mode and the Redshift Object tag) and next to Redshift; what is not translated named
  # once per kind. Field XParticles: loads X-Particles (skipped where it is not installed).
  @{ Name = "xparticles_geometry"; XParticles = $true; Settings = @{ g_cyclesRenderDumpFile = "<file>" }
     Covers = @("${P}scene/xparticles_*", "${P}scene/curves_export.*", "${P}scene/redshift_ids.h", "${P}scene/scene_dump.*",
                "${B}scene/curves.py", "${P}scene/blend_saver.*", "tests/bridge/curves_check.py") },
  # What of Cycles 4D (INSYDIUM's Cycles renderer, inside X-Particles' Fused) a scene holds, named in the console once per kind
  # (0.4.0): its light objects, sky, environment, volume, its object, light, curve and attribute tags, its materials, the
  # camera tag on the render camera, its render settings; none where they are switched off or absent. Field XParticles.
  @{ Name = "cycles4d_notes"; XParticles = $true; Settings = @{ g_cyclesRenderDumpFile = "<file>" }
     Covers = @("${P}scene/cycles4d_*", "${P}scene/scene_exporter.*", "${P}scene/scene_dump.*") },
  # Cycles 4D's lights and world (0.4.0), next to Cycles 4D itself: soft box and ring light on a card (strengths, colours), the
  # soft box's screen seen; the spot light on its own (Cycles 4D renders no light from it); Cinema 4D's lights in a scene set up for
  # Cycles 4D (omni, spot, area, disc, a sun and the cyLight tag) and outside one; the black world, the cySky; the switch "Lights and
  # World" off; the console lines. Field XParticles.
  @{ Name = "cycles4d_lights"; XParticles = $true
     Covers = @("${P}scene/cycles4d_*", "${P}scene/light_export.*", "${P}scene/environment_export.*", "${P}scene/scene_exporter.*",
                "${P}materials/material_export.*", "${P}videopost/render_settings_*", "tools/make_settings.py") },
  # Cycles 4D's camera and object tags (0.4.0), next to Cycles 4D itself: the cyCamera tag's exposure and depth of field (blur
  # sizes, ratio, blades; F-Stop against the thin lens), the Cycles Camera tag winning; the cyObject tag's visibility as inherited,
  # shadow and shadow catcher; the switch "Camera and Object Tags" off; the console lines. Field XParticles.
  @{ Name = "cycles4d_camera"; XParticles = $true
     Covers = @("${P}scene/cycles4d_*", "${P}scene/camera_export.*", "${P}scene/imager_export.*", "${P}scene/scene_exporter.*",
                "${P}ipr/ipr_controller.*", "${P}videopost/render_settings_*", "tools/make_settings.py") },
  # The particles of an X-Particles emitter (0.4.0), read through X-Particles' Python module from the plugin, next to Redshift
  # with its Object tag (geometry, the Scale Multiplier, Redshift's user data nodes and a Cycles graph's Attribute node reading
  # colour, age, id, size, life, velocity, distance, group, mass, temperature; the default material); as sent (a .blend read in
  # Blender); a bare emitter (0.4.0: its sizes and colours, as sent), which tag decides (the Cycles Object tag's
  # "Render Particles as Spheres" and Size Multiplier, Redshift's "Disabled", Cycles 4D's tag), an emitter a generator or trail
  # links; no module; 100 000 particles timed; the IPR; frame by frame on the command-line renderer. Field XParticles.
  @{ Name = "xparticles_particles"; XParticles = $true
     Settings = @{ g_cyclesRenderCapture = "<file>"; g_cyclesRenderLogCalls = "true"; g_cyclesRenderIprTest = "true"; g_cyclesRenderDumpFile = "<file>" }
     Covers = @("${P}scene/xparticles_*", "${P}scene/curves_export.*", "${P}scene/element_data.*", "${P}scene/redshift_ids.h",
                "${P}tags/object_tag.*", "${R}description/tcyclesobject.*",
                "${P}materials/redshift_scene_data.*", "${B}scene/pointclouds.py", "${P}scene/blend_saver.*", "tests/bridge/pointcloud_check.py") },
  # Redshift's Sun & Sky as a look-alike (0.3.0): the sky's and the sun's light, colour and what the camera sees by sun
  # elevation and sky model, "Background" off, the multiplier, a lone Physical Sun, Cycles and Eevee.
  @{ Name = "redshift_sky"; Tier = "versions"; Covers = @("${P}scene/redshift_sky.*", "${P}scene/environment_export.*", "${P}scene/light_export.*", "${P}scene/redshift_ids.h",
                                      "${P}scene/scene_exporter.*", "${B}scene/world.py", "${B}scene/lights.py", "tests/c4d/data/redshift_sun_sky.c4d") },
  # Every Redshift light case against Redshift's own render (units, shapes, scale, spread,
  # decay, temperature in two render spaces), Eevee beside it, the IPR's light-only update, "Take Values".
  @{ Name = "redshift_lights"; Tier = "versions"; Settings = @{ g_cyclesRenderIprTest = "true" }
     Covers = @("${P}scene/light_export.*", "${P}scene/redshift_ids.h", "${P}scene/document_colors.*", "${P}lights/light_tag.*", "${P}lights/light_settings.*", "${B}scene/lights.py",
                "${P}scene/scene_exporter.*", "${P}scene/coords.*", "tests/c4d/lib/redshift_basic.py") },
  # An object without a material in its display colour (0.3.0), against Redshift and the Standard renderer, OCIO and Basic.
  @{ Name = "display_colour"; Tier = "versions"; Covers = @("${P}scene/scene_exporter.*", "${P}materials/material_export.*", "${P}scene/document_colors.*", "tests/c4d/lib/redshift_basic.py") },
  # Cinema 4D's Background object (0.3.0): what the camera sees, against the Standard renderer; it lights nothing.
  @{ Name = "background_object"; Covers = @("${P}scene/environment_export.*", "${P}scene/scene_exporter.*", "${B}scene/world.py") },
  @{ Name = "noise_shader"; Settings = @{ g_cyclesRenderIprTest = "true" }; Covers = @("${P}materials/shader_noise.*", "${P}materials/noise_lookalike.*", "${P}materials/shader_translate.*") },
  # The Falloff shader and every blend mode of the Fusion and Layer shaders as nodes, against the Standard renderer (0.3.0).
  @{ Name = "shader_layers"; Covers = @("${P}materials/shader_translate.*", "${P}materials/shader_blend.*", "${P}materials/shader_layer.*", "${B}scene/materials.py") },
  # The fog of Cinema 4D's Environment object as a world volume, against the Standard renderer (0.3.0).
  @{ Name = "environment_fog"; Covers = @("${P}scene/environment_export.*", "${P}scene/scene_exporter.*", "${B}scene/world.py") },
  # The Cel shader (Eevee exactly through Shader to RGB, a look-alike in Cycles) and the Lumas shader, against the Standard renderer (0.3.0).
  @{ Name = "toon"; Covers = @("${P}materials/shader_lighting.*", "${P}materials/shader_translate.*", "${P}materials/shader_layer.*", "${P}scene/light_falloff.*", "${B}scene/materials.py") },
  # What renders in Redshift or the Standard renderer and is not translated is named in the console (0.3.0).
  @{ Name = "untranslated_notes"; Tier = "versions"; Covers = @("${P}scene/scene_exporter.*", "${P}materials/redshift_material.*", "${P}scene/redshift_ids.h") },
  # Objects as sources (0.3.0): the Texture Coordinate node's link to an object of the scene, its axes in the picture
  # (a null, moved, turned, through its parent, a camera, a hidden cube, named twice, deleted, saved and loaded, Eevee),
  # nothing more sent without one, and the IPR sending the `empty` alone while the object moves, Cycles and Eevee.
  @{ Name = "node_objects"; Settings = @{ g_cyclesRenderIprTest = "true"; g_cyclesRenderCapture = "<file>" }
     Covers = @("${P}nodespace/object_link.*", "${P}nodespace/cycles_nodespace.*", "${P}nodespace/cycles_nodes_table.h", "${P}materials/cycles_node_material.*",
                "${P}materials/material_export.*", "${P}scene/scene_exporter.*", "${P}ipr/ipr_controller.*", "${P}ipr/ipr_testhook.*", "${R}nodes/*",
                "tools/make_nodes.py", "${B}scene/objects.py", "${B}scene/materials.py", "${B}scene/__init__.py") },
  @{ Name = "cycles_nodes"; Tier = "versions"; Settings = @{ g_cyclesRenderIprTest = "true"; g_cyclesRenderCapture = "<file>" }
     Covers = @("${P}nodespace/*", "${P}materials/cycles_*", "${R}nodes/*", "tools/make_nodes.py", "tools/dump_blender_nodes.py", "${B}scene/materials.py", "${P}ipr/ipr_testhook.*") },
  # Converting a material (0.4.0): a material of each kind and of each gap of the design translated, written as a material of
  # Cycles nodes and translated again is the same graph after the normal form of tests/c4d/lib/graph_normal.py (Color Ramps of 20 and
  # 32 stops, a Float Curve, texel sizes, a baked file kept, a named colour space in a Basic document, a presence flag announced, a
  # volume inside a mesh); the places written are the Node Editor's own type; each original and its conversion render alike.
  @{ Name = "convert_roundtrip"; Tier = "versions"; Settings = @{ g_cyclesRenderIprTest = "true" }
     Covers = @("${P}materials/cycles_graph_writer.*", "${P}nodespace/node_place.*", "${P}session/json_reader.*", "${P}ipr/ipr_testhook_convert.cpp",
                "${P}materials/material_export.*", "${P}materials/cycles_node_material.*", "${P}materials/node_graph.*", "${P}nodespace/cycles_nodes.*",
                "${P}nodespace/cycles_nodes_table.h", "${R}nodes/*", "tools/make_nodes.py", "tests/c4d/lib/graph_normal.py") },
  # The command "Convert to Cycles Material" (0.4.0): greyed without a selection; a mixed selection converted beside the
  # originals (Standard, Redshift, Standard node material), the others passed over and counted (Cycles nodes, Hair, an Octane material
  # saved with Octane and opened without it, tests/c4d/data/octane_material.c4d); one undo step and redo; each original and its
  # conversion rendered alike; "Replace on Objects" and its undo; the pictures kept in "tex" and used again; a document never saved
  # with its folder question answered through the test hook.
  @{ Name = "convert_command"; Settings = @{ g_cyclesRenderIprTest = "true" }
     Covers = @("${P}materials/convert_command.*", "${P}materials/convert_material.*", "${P}materials/cycles_graph_writer.*", "${P}materials/material_export.*",
                "${P}materials/exchange_material.*", "${P}ipr/ipr_testhook_convert.cpp", "${P}ids.h", "tests/c4d/data/octane_material.c4d") },
  # Octane materials converted by "Convert to Cycles Material" (0.4.0): every material type the exporter translates (the Octane
  # Material's six types, with an Image Texture, a Noise and Checks, Standard Surface, Mix, Composite, Layered, Null, Shadow Catcher,
  # Portal, OpenPBR, Physical Optics, Hair; Clipping and MaterialX Surface in their grey) each rendered in Cycles Render next to its
  # original there. Field Octane: Octane is loaded (nothing is rendered with it).
  @{ Name = "convert_octane"; Octane = $true; Settings = @{ g_cyclesRenderIprTest = "true" }
     Covers = @("${P}materials/convert_command.*", "${P}materials/convert_material.*", "${P}materials/cycles_graph_writer.*", "${P}materials/octane_*",
                "${P}scene/octane_ids.h", "tests/c4d/lib/octane.py") },
  # A material of Cycles nodes converted to a Redshift material (0.4.0; "Convert to Redshift Material"): per node kind the
  # original in Cycles Render (A), the conversion in Redshift (B) and in Cycles Render (C), A-B within 0.05 and A-C within 0.005
  # (the forward translation's inverse; its known differences with their own limits); the lines of what is left out, the refusals of
  # an empty surface and of a world material, the names and places; the command with its pass-overs, undo and "Replace on Objects"
  # remembered apart; a Redshift material converted to Cycles and back.
  @{ Name = "convert_redshift"; Settings = @{ g_cyclesRenderIprTest = "true" }
     Covers = @("${P}materials/redshift_writer.*", "${P}materials/convert_from_cycles.*", "${P}materials/cycles_graph_view.*", "${P}materials/convert_command.*",
                "${P}materials/redshift_material.*", "${P}materials/redshift_nodes.*", "${P}materials/cycles_node_material.*", "${P}nodespace/node_place.*",
                "${P}ipr/ipr_testhook_convert.cpp", "${P}ids.h") },
  # A material of Cycles nodes converted to Octane materials (0.4.0; "Convert to Octane Material"): per node kind on balls under a
  # uniform white the original in Cycles Render (A), the conversion in Octane (B) and in Cycles Render (C), A-B within 0.07 and A-C
  # within 0.01 (the forward translation's inverse; its known differences and the steps per channel in ACEScg with their own limits),
  # the colour nodes again in a Basic document; the Transform and OpenPBR's pins read back, a Mix material's parts, the lines and
  # refusals; the command with its pass-overs, the parts in one undo step and "Replace on Objects" remembered apart; an Octane
  # material converted to Cycles and back. Field Octane.
  @{ Name = "convert_to_octane"; Octane = $true; Settings = @{ g_cyclesRenderIprTest = "true" }
     Covers = @("${P}materials/octane_writer.*", "${P}materials/convert_from_cycles.*", "${P}materials/cycles_graph_view.*", "${P}materials/convert_command.*",
                "${P}materials/octane_*", "${P}scene/octane_ids.h", "${P}scene/document_colors.*", "${P}ipr/ipr_testhook_convert.cpp", "${P}ids.h",
                "tests/c4d/lib/octane.py") },
  # A material of Cycles nodes converted to a node material of the Standard node space (0.4.0; "Convert to Standard Node Material",
  # a look-alike of BSDF layers): per node kind the original in Cycles Render (A) and the conversion in the Standard renderer (B),
  # compared on the ball (the floor differs between the two renderers whatever the ball wears): within 0.2, 0.07 for an exact rule,
  # the look-alikes' own limits with their reasons; the lines and refusals, the names and places; the command with its pass-overs,
  # undo and "Replace on Objects" remembered apart; a Standard node material converted to Cycles and back.
  @{ Name = "convert_to_standard_nodes"; Settings = @{ g_cyclesRenderIprTest = "true" }
     Covers = @("${P}materials/standard_node_writer.*", "${P}materials/convert_from_cycles.*", "${P}materials/cycles_graph_view.*", "${P}materials/convert_command.*",
                "${P}materials/cycles_node_material.*", "${P}materials/exchange_material.*", "${P}nodespace/node_place.*", "${P}scene/document_colors.*",
                "${P}ipr/ipr_testhook_convert.cpp", "${P}ids.h") },
  @{ Name = "native_material"; OnHold ="the Cycles Native Material is on hold"; Settings = @{ g_cyclesRenderIprTest = "true"; g_cyclesRenderNativeMaterial = "true" }
     Covers = @("${P}materials/native_material.*", "${B}scene/native.py", "${R}description/mcyclesnative.*", "${R}strings_en-US/description/mcyclesnative.str", "${R}native_default.preview", "tools/make_native_placeholder.py") },
  # The Cycles Camera tag's custom (OSL) lens (0.5.0): a script typed in and from a file, a switch and a number parameter, against the
  # perspective picture (mirrored as the script says, zoomed by its focal length); Eevee, a broken script, no script, a missing file,
  # an unknown parameter and an unreadable line named in the console.
  @{ Name = "camera_osl"
     Covers = @("${P}tags/camera_tag.*", "${R}description/tcyclescamera.*", "${R}strings_en-US/description/tcyclescamera.str", "${P}scene/camera_export.*",
                "${B}scene/cameras.py") },
  @{ Name = "camera_tag"; Tier = "versions"; Settings = @{ g_cyclesRenderIprTest = "true"; g_cyclesRenderCapture = "<file>" }
     Covers = @("${P}tags/camera_tag.*", "${R}description/tcyclescamera.*", "${R}strings_en-US/description/tcyclescamera.str", "${P}scene/camera_export.*",
                "${B}scene/cameras.py", "${P}ipr/ipr_controller.*", "${R}icons/*", "tools/make_icons.py") },
  # The Imager tab of the Cycles Camera tag (0.3.0): the layers set as the Attribute Manager sets them,
  # the item sent, the picture with and without effects, opacity, order, Eevee, an effect the Blender in use
  # lacks, another camera, saving, copying, undo, and the IPR (its picture the final frame's, a value alone).
  @{ Name = "imager"; Tier = "versions"; Settings = @{ g_cyclesRenderIprTest = "true"; g_cyclesRenderCapture = "<file>" }
     Covers = @("${P}tags/imager_*", "${P}gui/*", "${P}tags/camera_tag.*", "${P}scene/imager_export.*", "${P}scene/imager_built.*", "${P}materials/node_graph.*", "${R}description/tcyclescamera.*",
                "${R}strings_en-US/description/tcyclescamera.str", "${P}ipr/ipr_controller.*", "${P}scene/scene_exporter.*", "${P}scene/scene_writer.*", "${P}sdk_compat.h",
                "${B}scene/compositor.py", "${B}scene/blend_effects.py", "${B}final/__init__.py",
                "${B}viewport/__init__.py", "${B}server.py", "tools/make_effects.py", "tools/dump_blender_effects.py") },
  # The camera's exposure in its two places (0.3.0): the Imager layer "Exposure" and the Color tab, each
  # doubling the picture per stop and agreeing with the other, Cycles and Eevee, final frames and the IPR.
  @{ Name = "camera_exposure"; Tier = "versions"; Settings = @{ g_cyclesRenderIprTest = "true"; g_cyclesRenderCapture = "<file>" }
     Covers = @("${P}tags/imager_*", "${P}tags/camera_tag.*", "${P}scene/imager_export.*", "${P}scene/redshift_camera.*", "${R}description/tcyclescamera.*",
                "${R}strings_en-US/description/tcyclescamera.str", "${P}ipr/ipr_controller.*", "${B}scene/compositor.py", "${B}scene/blend_effects.py", "${B}final/__init__.py",
                "${B}viewport/__init__.py", "tools/make_effects.py", "tools/dump_blender_effects.py") },
  # The engine of an Imager layer (0.3.0): a layer for the other engine changes nothing, final frames and the IPR.
  @{ Name = "imager_engine"; Settings = @{ g_cyclesRenderIprTest = "true"; g_cyclesRenderCapture = "<file>" }
     Covers = @("${P}tags/imager_*", "${P}scene/imager_export.*", "${R}description/tcyclescamera.*", "${P}ipr/ipr_controller.*",
                "${P}scene/scene_exporter.*") },
  # The Imager effect "Edges" (0.3.0): lines on the outline and creases of a known cube from depth, normals and the
  # picture, Cycles and Eevee, final frames and the IPR (the picture's edges in the IPR with Cycles).
  @{ Name = "imager_edges"; Settings = @{ g_cyclesRenderIprTest = "true"; g_cyclesRenderCapture = "<file>" }
     Covers = @("${P}scene/imager_built.*", "${P}scene/imager_export.*", "${P}tags/imager_effects*", "${B}scene/compositor.py", "${B}scene/blend_effects.py", "${B}server.py",
                "${B}final/__init__.py", "${B}viewport/__init__.py", "tools/make_effects.py", "tools/dump_blender_effects.py") },
  # Line Art on the Cycles Object tag (0.3.0): the tab, lines on a cube's outline and creases and nowhere else, the
  # width in pixels and in document units at two distances, a custom camera, two tags, a Cloner's clones, a fog left
  # out and named, Cycles and Eevee, final frames and the IPR (the lines following the IPR's own view, off, deleted).
  @{ Name = "line_art"; Settings = @{ g_cyclesRenderIprTest = "true"; g_cyclesRenderCapture = "<file>" }
     Covers = @("${P}scene/lines_export.*", "${P}tags/object_tag.*", "${R}description/tcyclesobject.*", "${R}strings_en-US/description/tcyclesobject.str",
                "${P}scene/scene_exporter.*", "${P}scene/camera_export.*", "${P}ipr/ipr_controller.*", "${B}scene/lines.py", "${B}scene/cameras.py",
                "${B}server.py", "${B}viewport/__init__.py", "${B}final/__init__.py") },
  # Redshift's camera effects and RS Post-Effects translated into Imager layers, against Redshift (0.3.0): tone
  # mapping, white point, vignetting, colour controls' exposure, bloom, streak, the order, by hand = translated, the switch.
  @{ Name = "redshift_effects"; Settings = @{ g_cyclesRenderIprTest = "true"; g_cyclesRenderCapture = "<file>" }
     Covers = @("${P}scene/redshift_camera.*", "${P}scene/imager_built.*", "${P}scene/imager_export.*", "${P}tags/imager_effects*",
                "${P}videopost/render_settings_*", "${R}description/vpcyclesrender.*", "tools/make_settings.py", "tools/make_effects.py", "${B}scene/compositor.py", "${B}scene/blend_effects.py") },
  # Redshift's view in a Basic document by the switch "View in Basic Color Management" (0.3.0), against Redshift: the
  # dome curve and coloured domes, Multi-Pass on and off, "Compensate for View Transform" off, Cycles and Eevee, final frames and
  # the IPR (window, snapshot); the switch off, an OCIO document and a Basic one without a Redshift light unchanged; the order
  # with the Imager; the console.
  @{ Name = "redshift_view"; Tier = "versions"; Settings = @{ g_cyclesRenderIprTest = "true" }
     Covers = @("${P}scene/redshift_view.*", "${P}scene/document_colors.*", "${P}videopost/cycles_videopost.*", "${P}ipr/ipr_image_area.*",
                "${P}scene/environment_export.*", "${P}sdk_compat.h", "${P}videopost/render_settings_*", "${R}description/vpcyclesrender.*",
                "tools/make_settings.py", "tests/c4d/lib/redshift_basic.py") },
  # A Redshift camera's exposure ("EV Only", "Filmic", the shutter type "Movie", the Units Mode), against Redshift (0.3.0).
  @{ Name = "redshift_camera"; Tier = "versions"; Settings = @{ g_cyclesRenderCapture = "<file>" }
     Covers = @("${P}scene/redshift_camera.*", "${P}scene/imager_export.*", "${P}scene/camera_export.*", "${P}scene/light_export.*", "${P}scene/redshift_ids.h",
                "${B}scene/compositor.py", "${B}scene/blend_effects.py") },
  # The Redshift camera's depth of field (and the RS Camera tag's) and Redshift lights' Softness, against Redshift (0.3.0):
  # blur radii before and behind the focus, blades, aspect, a focus object, the Cycles Camera tag's precedence, Eevee,
  # the IPR; the shadow edge's width of point, spot and infinite lights.
  @{ Name = "redshift_blur"; Tier = "versions"; Settings = @{ g_cyclesRenderIprTest = "true" }
     Covers = @("${P}scene/redshift_camera.*", "${P}scene/camera_export.*", "${P}scene/light_export.*", "${P}scene/redshift_ids.h",
                "${B}scene/cameras.py", "${B}scene/lights.py") },
  @{ Name = "ipr"; Tier = "smoke"; Settings = @{ g_cyclesRenderIprTest = "true"; g_cyclesRenderCapture = "<file>" }
     Covers = @("${P}ipr/ipr_controller.*", "${P}ipr/ipr_worker.*", "${P}ipr/ipr_testhook.*", "${P}ipr/ipr_trace.*", "${P}platform/process_stats*", "${B}viewport/*") },
  @{ Name = "ipr_reuse"; Settings = @{ g_cyclesRenderIprTest = "true" }
     Covers = @("${P}scene/scene_writer.*", "${P}scene/scene_exporter.*", "${P}scene/mesh_export.*", "${P}ipr/ipr_controller.*", "${P}ipr/ipr_testhook.*",
                "${P}prefs/settings.*", "${P}prefs/prefs_page.*", "${R}description/prefscyclesrender.*", "${R}strings_en-US/description/prefscyclesrender.str",
                "${P}session/protocol.*", "${B}protocol.py", "${B}scene/__init__.py", "${P}materials/material_export.*") },
  @{ Name = "ipr_lights"; Retry = "a light sent alone must take under a quarter of a whole export's milliseconds"; Settings = @{ g_cyclesRenderIprTest = "true" }
     Covers = @("${P}ipr/ipr_controller.*", "${P}ipr/ipr_testhook.*", "${P}scene/scene_exporter.*", "${P}scene/scene_writer.*", "${P}scene/light_export.*",
                "${P}lights/*", "${B}scene/lights.py") },
  # What a step of a change in progress sends alone and what it exports whole, the gate
  # on redraws, the settle export, a heavy generator judged without a pass over its data. It runs the
  # kinds of change of ipr_reuse.py as well (it reads that script).
  @{ Name = "ipr_optimized"; Retry = "a step sent alone must take under 5 ms, beside a heavy generator under 2 ms"; Tier = "versions"; Settings = @{ g_cyclesRenderIprTest = "true" }
     Covers = @("${P}ipr/ipr_controller.*", "${P}ipr/ipr_testhook.*", "${P}scene/scene_exporter.*", "${P}scene/scene_writer.*", "${P}scene/mesh_export.*",
                "${P}scene/light_export.*", "${P}scene/camera_export.*", "${P}prefs/settings.*", "${P}prefs/prefs_page.*", "${R}description/prefscyclesrender.*",
                "${R}strings_en-US/description/prefscyclesrender.str", "${B}scene/objects.py", "${B}scene/__init__.py", "tests/c4d/ipr_reuse.py",
                "${P}materials/material_export.*") },
  # The manual mode (Preferences, "Refresh Whole Scene Only on Reload"): steps only, never a whole export
  # by itself; what cannot go alone waits for Reload, which sends what differs.
  @{ Name = "ipr_manual"; Settings = @{ g_cyclesRenderIprTest = "true" }
     Covers = @("${P}ipr/ipr_controller.*", "${P}prefs/settings.*", "${P}prefs/prefs_page.*", "${R}description/prefscyclesrender.*",
                "${R}strings_en-US/description/prefscyclesrender.str") },
  # The values that follow inside an evaluation of the document (an Attribute Manager drag): a
  # camera's, the parameters of primitives and generators, deformers; single objects collected again and
  # their meshes sent alone, what still waits for the end, the guard after a heavy mesh.
  @{ Name = "ipr_values"; Retry = "a heavy step's guard is judged by milliseconds"; Settings = @{ g_cyclesRenderIprTest = "true" }
     Covers = @("${P}ipr/ipr_controller.*", "${P}ipr/ipr_testhook.*", "${P}scene/scene_exporter.*", "${P}scene/scene_writer.*", "${P}scene/mesh_export.*",
                "${P}scene/light_export.*", "${P}scene/camera_export.*", "${P}tags/camera_tag.*", "${P}materials/material_export.*",
                "${B}scene/objects.py", "${B}scene/instancers.py", "${B}scene/meshes.py", "${B}scene/__init__.py") },
  @{ Name = "ipr_navigate"; Settings = @{ g_cyclesRenderIprTest = "true" }
     Covers = @("${P}ipr/ipr_navigation.*", "${P}ipr/ipr_controller.*", "${P}ipr/ipr_testhook.*", "${P}scene/camera_export.*", "${P}scene/scene_exporter.*",
                "${P}tags/camera_tag.*", "${P}prefs/settings.*", "${B}viewport/*", "${B}scene/cameras.py") },
  @{ Name = "output"; Settings = @{ g_cyclesRenderIprTest = "true" }
     Covers = @("${P}videopost/output_settings.*", "${P}videopost/render_settings_*", "${P}videopost/cycles_videopost.*", "${P}scene/camera_export.*", "${P}ipr/ipr_controller.*",
                "${R}description/vpcyclesrender.*", "${R}strings_en-US/description/vpcyclesrender.str", "tools/make_settings.py", "${B}final/__init__.py") },
  @{ Name = "image_nodes"; Settings = @{ g_cyclesRenderIprTest = "true" }
     Covers = @("${P}nodespace/path_commands.*", "${P}nodespace/cycles_nodespace.*", "${P}materials/cycles_node_material.*", "${P}materials/material_export.*",
                "${R}nodes/*", "tools/make_nodes.py", "${P}ipr/ipr_testhook.*") },
  @{ Name = "ipr_add"; Tier = "versions"; Settings = @{ g_cyclesRenderIprTest = "true" }; Covers = @("${P}ipr/ipr_add.*", "${P}ipr/ipr_dialog.*", "${P}ipr/ipr_testhook.*", "${P}lights/light_tag.*", "${P}lights/light_object.*") },
  @{ Name = "cycles_lights"; Settings = @{ g_cyclesRenderIprTest = "true"; g_cyclesRenderCapture = "<file>" }
     Covers = @("${P}lights/*", "${R}description/ocycleslight.*", "${R}description/tcycleslight.*", "${R}strings_en-US/description/ocycleslight.str",
                "${R}strings_en-US/description/tcycleslight.str", "${P}scene/light_export.*", "${B}scene/lights.py", "${R}icons/*", "tools/make_icons.py",
                "${P}ipr/ipr_testhook.*", "${P}scene/scene_exporter.*") },
  # The Cycles Fog object (0.3.0): Beer-Lambert, colours, emission, shape against a Cube of the
  # Standard renderer, the check, the IPR's move and value alone, the Add menu; the noise; the texture,
  # which shares the shader fingerprint of the material exporter.
  @{ Name = "fog_object"; Tier = "versions"; Settings = @{ g_cyclesRenderIprTest = "true"; g_cyclesRenderCapture = "<file>" }
     Covers = @("${P}objects/fog_object.*", "${P}scene/fog_export.*", "${R}description/ocyclesfog.*", "${R}strings_en-US/description/ocyclesfog.str",
                "${P}ipr/ipr_add.*", "${P}scene/volume_export.*", "${B}scene/volumes.py", "${B}scene/meshes.py", "${R}icons/*", "tools/make_icons.py",
                "${P}materials/material_export.*") },
  # The Cycles Environment object (0.3.0): colour, HDRI against the Sky in 22 directions, Blender's Sky
  # Texture and its sun, which environment is used, the world written alone in the IPR.
  @{ Name = "environment_object"; Tier = "versions"; Settings = @{ g_cyclesRenderIprTest = "true"; g_cyclesRenderCapture = "<file>" }
     Covers = @("${P}objects/environment_object.*", "${P}scene/environment_export.*", "${R}description/ocyclesenvironment.*",
                "${R}strings_en-US/description/ocyclesenvironment.str", "${P}ipr/ipr_add.*", "${P}ipr/ipr_controller.*", "${B}scene/world.py",
                "${R}icons/*", "tools/make_icons.py", "${P}nodespace/cycles_nodes_table.h",
                "${P}materials/cycles_material.*", "${P}materials/cycles_node_material.*", "${P}nodespace/path_commands.*") },
  # The Cycles Scatter object (0.3.0): the four distributions and their determinism, the restrictions,
  # Normal Align, MoGraph effectors and fields (through effectors and on the object), the copies rendered against
  # the Standard renderer (places; a Cloner's clone colour), a surface below it, the IPR, 100,000 copies.
  @{ Name = "scatter_object"; Tier = "versions"; Settings = @{ g_cyclesRenderIprTest = "true"; g_cyclesRenderCapture = "<file>" }
     Covers = @("${P}objects/scatter_*", "${R}description/ocyclesscatter.*", "${R}strings_en-US/description/ocyclesscatter.str",
                "${P}scene/scene_exporter.*", "${P}ipr/ipr_add.*", "${P}ipr/ipr_dialog.*", "${P}ipr/ipr_testhook.*", "${B}scene/instancers.py",
                "${R}icons/*", "tools/make_icons.py") },
  # The Cycles Proxy object (0.3.0): the file read by a Blender (the menu, the box, stale content), the
  # proxy's place against the same boxes built natively, two proxies of one file, a named collection, what is
  # not there, the frame offset, the file's lamp, the IPR (a move alone), a Cloner's and a Scatter's copies.
  @{ Name = "proxy_object"; Settings = @{ g_cyclesRenderIprTest = "true"; g_cyclesRenderCapture = "<file>" }
     Covers = @("${P}objects/proxy_object.*", "${P}scene/proxy_export.*", "${R}description/ocyclesproxy.*", "${R}strings_en-US/description/ocyclesproxy.str",
                "${P}scene/scene_exporter.*", "${P}ipr/ipr_add.*", "${P}ipr/ipr_dialog.*", "${P}ipr/ipr_testhook.*", "${P}nodespace/path_commands.*",
                "${B}scene/proxies.py", "${B}scene/__init__.py", "${B}server.py", "${R}icons/*", "tools/make_icons.py", "tests/bridge/make_proxy_blend.py") },
  # The Cycles Splat object (0.4.0): what it reads of a .ply, an .spz and a .splat for the viewport (once), and on Blender 5.3
  # the markers of a file of the test's own against balls built where the rule puts them (each format, each coordinate
  # conversion, moved, turned and scaled; the matrix sent), tint, lit, Alpha Min, visibility, a material of Cycles nodes, what
  # is missing named, the IPR (a move alone, a tint, another file, switched off); on Blender 5.0 to 5.2 the console's line
  # that splats need 5.3, no item, the rest rendered. Its numbered file sequence: the range detected, the file of a frame
  # inside and outside the range with each setting, a missing file held or nothing and named, each file read once for the
  # viewport; rendered at several frames, followed by the IPR when the time changes, an animation through Commandline.exe.
  # Run it with -Blender 5.3 and with the default.
  @{ Name = "splat_object"; Tier = "versions"; Settings = @{ g_cyclesRenderIprTest = "true"; g_cyclesRenderCapture = "<file>" }
     Covers = @("${P}objects/splat_object.*", "${P}scene/splat_export.*", "${P}scene/splat_file.*", "${R}description/ocyclessplat.*",
                "${R}strings_en-US/description/ocyclessplat.str", "${P}scene/scene_exporter.*", "${P}ipr/ipr_add.*", "${P}ipr/ipr_dialog.*",
                "${P}ipr/ipr_testhook.*", "${B}scene/splats.py", "${B}scene/splat_files.py", "${R}icons/*", "tools/make_icons.py",
                "tests/bridge/splat_data.py") },
  @{ Name = "light_enable"; Tier = "versions"; Settings = @{ g_cyclesRenderIprTest = "true" }
     Covers = @("${P}scene/light_export.*", "${P}scene/scene_exporter.*", "${P}lights/*", "${P}ipr/ipr_controller.*", "${B}scene/lights.py", "tests/scenes/old/*") },
  @{ Name = "light_shadows"; Tier = "versions"; Covers = @("${P}scene/light_export.*", "${P}lights/*", "${B}scene/lights.py") },
  @{ Name = "editor_camera"; Settings = @{ g_cyclesRenderIprTest = "true" }
     Covers = @("${P}scene/camera_export.*", "${P}ipr/ipr_controller.*", "${B}scene/cameras.py", "${B}viewport/*") },
  @{ Name = "devices"; Settings = @{ g_cyclesRenderIprTest = "true"; g_cyclesRenderCapture = "<file>" }
     Covers = @("${P}prefs/devices.*", "${P}prefs/prefs_page.*", "${R}description/prefscyclesrender.*", "${R}strings_en-US/description/prefscyclesrender.str",
                "${P}videopost/render_settings_map.*", "${B}render/devices.py", "${B}render/settings.py", "${P}ipr/ipr_testhook.*") },
  # The device really used (final frames and the IPR), the threads left free, the priority rule.
  @{ Name = "ipr_device"; Settings = @{ g_cyclesRenderIprTest = "true"; g_cyclesRenderCapture = "<file>" }
     Covers = @("${P}prefs/devices.*", "${P}prefs/settings.*", "${P}prefs/prefs_page.*", "${R}description/prefscyclesrender.*",
                "${R}strings_en-US/description/prefscyclesrender.str", "${P}videopost/render_settings_*", "${R}description/vpcyclesrender.*",
                "${R}strings_en-US/description/vpcyclesrender.str", "tools/make_settings.py", "${P}platform/process_stats*",
                "${P}ipr/ipr_controller.*", "${P}ipr/ipr_worker.*", "${P}ipr/ipr_testhook.*", "${B}render/*", "${B}viewport/*") },
  @{ Name = "default_engine"; Settings = @{ g_cyclesRenderIprTest = "true" }
     Covers = @("${P}prefs/settings.*", "${P}prefs/prefs_page.*", "${R}description/prefscyclesrender.*", "${R}strings_en-US/description/prefscyclesrender.str",
                "${P}videopost/cycles_videopost.*", "${P}videopost/render_settings_map.*", "${P}ipr/ipr_controller.*", "${P}ipr/ipr_testhook.*", "tools/make_settings.py") },
  @{ Name = "ipr_region"; Settings = @{ g_cyclesRenderIprTest = "true" }; Covers = @("${P}ipr/ipr_controller.*", "${P}ipr/ipr_worker.*", "${B}viewport/*") },
  @{ Name = "colour"; Settings = @{ g_cyclesRenderIprTest = "true" }
     Covers = @("${P}scene/document_colors.*", "${P}ipr/ipr_image_area.*", "${P}ipr/ipr_controller.*", "${P}materials/shader_translate.*", "${P}materials/material_export.*", "${B}render/settings.py") },
  @{ Name = "denoise"; Settings = @{ g_cyclesRenderIprTest = "true" }; Covers = @("${P}videopost/render_settings_*", "${P}ipr/ipr_controller.*", "${B}render/settings.py", "${B}viewport/*") },
  @{ Name = "baked_files"; Settings = @{ g_cyclesRenderIprTest = "true" }; GoneAfter = $true
     Covers = @("${P}materials/baked_files.*", "${P}platform/file_lock*", "${P}materials/shader_translate.*") },
  # The scene saver "Blender (*.blend)" of File > Export (0.4.0), through SaveDocument: listed, its option, the file in a
  # plain Blender (names, camera, settings, packed and copied files) rendered as the plugin renders the document, with Cycles
  # Render (Cycles, Eevee) and the Standard renderer (the defaults, the Preferences' engine), packing, a folder made, a path
  # refused, the changed flag, no Blender left. Blender writes the file, so it also runs on the other Blender versions, and a
  # saver's interface is the SDK's, so on the other Cinema 4D versions. The log line says on which thread it was called.
  @{ Name = "export_blend"; Settings = @{ g_cyclesRenderLogCalls = "true" }
     Covers = @("${P}scene/blend_saver.*", "${P}scene/blend_export.*", "${P}scene/scene_writer.*", "${P}videopost/cycles_videopost.*",
                "${P}videopost/render_settings_map.*", "${R}description/fcyclesblendexport.*", "${R}strings_en-US/description/fcyclesblendexport.str",
                "${P}main.cpp", "${B}export/*", "tests/bridge/blend_check.py") },
  # A Cycles Render Scene opened (0.4.0): Blender builds a scene and exports it as a .crs (File > Export in Blender); the scene loader
  # (LoadDocument) builds the document, checked item by item against the file; the document rendered in Cycles Render against
  # Blender's own render of the scene; exported again as a .blend and rendered by Blender; Commandline.exe -cyclesrender-convert
  # writes the .c4d, with its exit codes and result files; a cut and a newer file refused. A loader's interface is the SDK's and
  # Blender writes the file, so it also runs on the other Cinema 4D and Blender versions.
  @{ Name = "crs_loader"; Tier = "versions"; Settings = @{ g_cyclesRenderLogCalls = "true" }
     Covers = @("${P}scene/crs_*", "${P}materials/cycles_graph_writer.*", "${P}videopost/render_settings_map.*", "${P}main.cpp", "${P}ids.h",
                "${B}export_crs/*", "tests/bridge/crs_scene.py", "tests/bridge/crs_plain.py", "tests/bridge/crs_export.py", "tests/bridge/crs_reader.py",
                "tests/bridge/blend_check.py") },
  # The same without a Blender it can start (g_cyclesRenderBlender names none): refused in a render's words, nothing written;
  # "Create Cycles Proxy" refused the same way before it asks for a file (read through the test hook).
  @{ Name = "export_blend_missing"; Settings = @{ g_cyclesRenderBlender = (Join-Path $out "no_blender_here\blender.exe"); g_cyclesRenderIprTest = "true" }
     Covers = @("${P}scene/blend_saver.*", "${P}prefs/settings.*", "${P}objects/proxy_command.*") },
  # "Create Cycles Proxy" (0.4.0; CallCommand, the file question answered through the test hook): the selection's file (in a
  # plain Blender: those objects and their materials only, no camera, the baked picture packed), the proxy at the first object's
  # place, read, selected, the originals switched off; the scene rendered with the proxy as before, a proxy of a proxy too; one
  # undo per run; "Hide Originals" off; refused, failing, only a camera; the IPR running meanwhile ("verify"); no Blender left.
  @{ Name = "create_proxy"; Settings = @{ g_cyclesRenderIprTest = "true" }
     Covers = @("${P}objects/proxy_command.*", "${P}objects/proxy_object.*", "${P}scene/proxy_export.*", "${P}scene/blend_saver.*",
                "${P}scene/blend_export.*", "${P}scene/scene_exporter.*", "${P}ids.h", "${B}export/*", "${B}scene/proxies.py", "tests/bridge/blend_check.py") },
  @{ Name = "ipr_window_checks"; Tier = "smoke"; Window = $true; CleanPrefs = $true; Settings = @{ g_cyclesRenderIprTest = "true"; g_cyclesRenderBlender = $Blender }
     Covers = @("${P}ipr/*", "${R}icons/*", "tools/make_icons.py", "${P}materials/material_preview.*", "${P}materials/baked_files.*", "${P}prefs/*", "${R}description/prefscyclesrender.*", "${R}strings_en-US/description/prefscyclesrender.str", "tests/c4d/harness/*") },
  @{ Name = "ipr_follow_window"; Window = $true; CleanPrefs = $true; Settings = @{ g_cyclesRenderIprTest = "true"; g_cyclesRenderBlender = $Blender }
     Covers = @("${P}ipr/ipr_dialog.*", "${P}ipr/ipr_controller.*", "${P}ipr/ipr_trace.*", "${P}ipr/ipr_image_area.*", "${P}ipr/ipr_scenehook.*", "${P}session/frame_watcher.*",
                "${B}viewport/*", "tests/c4d/harness/*") },
  @{ Name = "ipr_lights_window"; Window = $true; CleanPrefs = $true; Settings = @{ g_cyclesRenderIprTest = "true"; g_cyclesRenderBlender = $Blender }
     Covers = @("${P}ipr/ipr_scenehook.*", "${P}ipr/ipr_dialog.*", "${P}ipr/ipr_controller.*", "${P}ipr/ipr_trace.*", "${P}session/frame_watcher.*",
                "${P}scene/light_export.*", "${P}lights/*", "tests/c4d/harness/*") },
  @{ Name = "ipr_navigate_window"; Retry = "emulated mouse drags in the window's event loop, disturbed by input or load"; Window = $true; CleanPrefs = $true; Settings = @{ g_cyclesRenderIprTest = "true"; g_cyclesRenderBlender = $Blender }
     Covers = @("${P}ipr/ipr_navigation.*", "${P}ipr/ipr_image_area.*", "${P}ipr/ipr_dialog.*", "${P}ipr/ipr_controller.*", "${P}ipr/ipr_trace.*",
                "${P}ipr/ipr_scenehook.*", "${P}prefs/prefs_page.*", "${P}prefs/settings.*", "${R}description/prefscyclesrender.*",
                "${R}strings_en-US/description/prefscyclesrender.str", "${P}session/frame_watcher.*", "tests/c4d/lib/post_input.ps1", "tests/c4d/harness/*") },
  # The Preferences' live updates off and on in one running IPR: it sets them through the page, in
  # its own preferences folder.
  @{ Name = "ipr_live_window"; Retry = "emulated drags and playback in the window's event loop, judged by what arrives in time"; Window = $true; CleanPrefs = $true; Settings = @{ g_cyclesRenderIprTest = "true"; g_cyclesRenderBlender = $Blender }
     Covers = @("${P}ipr/ipr_dialog.*", "${P}ipr/ipr_controller.*", "${P}ipr/ipr_scenehook.*", "${P}ipr/ipr_trace.*", "${P}ipr/ipr_testhook.*",
                "${P}session/frame_watcher.*", "${P}prefs/settings.*", "${P}prefs/prefs_page.*", "${R}description/prefscyclesrender.*",
                "${R}strings_en-US/description/prefscyclesrender.str", "tests/c4d/harness/*") },
  # "Optimized Live Updates" on (the default) and off in one running IPR, with emulated
  # drags, view navigation and playback: what is sent during each and that Blender is in sync after.
  @{ Name = "ipr_optimized_window"; Retry = "emulated drags and playback in the window's event loop, judged by what arrives in time"; Window = $true; CleanPrefs = $true; Settings = @{ g_cyclesRenderIprTest = "true"; g_cyclesRenderBlender = $Blender }
     Covers = @("${P}ipr/ipr_dialog.*", "${P}ipr/ipr_controller.*", "${P}ipr/ipr_scenehook.*", "${P}ipr/ipr_trace.*", "${P}ipr/ipr_testhook.*",
                "${P}scene/scene_exporter.*", "${P}scene/scene_writer.*", "${P}scene/mesh_export.*", "${P}session/frame_watcher.*", "${P}prefs/settings.*",
                "${P}prefs/prefs_page.*", "${R}description/prefscyclesrender.*", "${R}strings_en-US/description/prefscyclesrender.str",
                "${B}scene/objects.py", "${P}materials/material_export.*", "tests/c4d/harness/*") },
  # Emulated Attribute Manager drags of camera values, parametric objects and deformers (also
  # with the evaluation on Cinema 4D's drawing thread, as a real slider's), a deformer dragged as a tool
  # does, a heavy mesh and the guard; with "Optimized Live Updates" off, as before.
  @{ Name = "ipr_values_window"; Retry = "emulated Attribute Manager drags in the window's event loop, judged by what arrives in time"; Window = $true; CleanPrefs = $true; Settings = @{ g_cyclesRenderIprTest = "true"; g_cyclesRenderBlender = $Blender }
     Covers = @("${P}ipr/ipr_dialog.*", "${P}ipr/ipr_controller.*", "${P}ipr/ipr_scenehook.*", "${P}ipr/ipr_trace.*", "${P}ipr/ipr_testhook.*",
                "${P}scene/scene_exporter.*", "${P}scene/scene_writer.*", "${P}scene/mesh_export.*", "${P}scene/camera_export.*",
                "${P}materials/material_export.*", "${P}session/frame_watcher.*", "${B}scene/objects.py", "${B}scene/instancers.py", "${B}scene/meshes.py",
                "tests/c4d/harness/*") },
  # The controller entered from two threads: during emulated drags with the evaluations on Cinema 4D's
  # drawing thread the IPR is stopped and the controller freed (timed into a step of that thread), the
  # camera it renders through is deleted or another one chosen, the document closed; Cinema 4D quits
  # with the IPR rendering.
  @{ Name = "ipr_threads_window"; Window = $true; CleanPrefs = $true; Settings = @{ g_cyclesRenderIprTest = "true"; g_cyclesRenderBlender = $Blender }
     Covers = @("${P}ipr/ipr_controller.*", "${P}ipr/ipr_scenehook.*", "${P}ipr/ipr_dialog.*", "${P}ipr/ipr_worker.*", "${P}ipr/ipr_trace.*",
                "${P}ipr/ipr_testhook.*", "${P}session/frame_watcher.*", "${P}scene/camera_export.*", "${P}main.cpp", "tests/c4d/harness/*") },
  # The Cycles Scatter read on the main thread while the drawing thread computes its copies (0.3.0,
  # the fault behind the maintainer's freeze): every read whole, a stop of the threads ends a long Poisson build.
  # (No Blender is started; the Blender setting only lets it share the window tests' start.)
  @{ Name = "scatter_threads_window"; Window = $true; CleanPrefs = $true; Settings = @{ g_cyclesRenderIprTest = "true"; g_cyclesRenderBlender = $Blender }
     Covers = @("${P}objects/scatter_*", "${P}scene/scene_exporter.*", "${P}ipr/ipr_testhook.*") },
  # At most about 30 frames a second shown, the last one always; the status line's device.
  @{ Name = "ipr_frames_window"; Window = $true; CleanPrefs = $true; Settings = @{ g_cyclesRenderIprTest = "true"; g_cyclesRenderBlender = $Blender }
     Covers = @("${P}ipr/ipr_dialog.*", "${P}ipr/ipr_image_area.*", "${P}ipr/ipr_controller.*", "${P}ipr/ipr_scenehook.*", "${P}ipr/ipr_trace.*",
                "${P}ipr/ipr_worker.*", "${P}ipr/ipr_testhook.*", "${P}session/frame_watcher.*", "${P}session/frame_reader.*",
                "${P}platform/process_stats*", "${B}viewport/*", "${B}render/*", "tests/bridge/frames.py", "tests/c4d/harness/*") },
  @{ Name = "new_light_window"; Window = $true; CleanPrefs = $true; Settings = @{ g_cyclesRenderIprTest = "true"; g_cyclesRenderBlender = $Blender }
     Covers = @("${P}ipr/ipr_add.*", "${P}lights/light_object.*", "tests/c4d/harness/*") },
  @{ Name = "baked_files_window"; Window = $true; CleanPrefs = $true; GoneAfter = $true; Settings = @{ g_cyclesRenderIprTest = "true"; g_cyclesRenderBlender = $Blender }
     Covers = @("${P}materials/baked_files.*", "${P}materials/material_preview.*", "tests/c4d/harness/*") },
  # File > "Export Blender File..." (0.4.0): refused without a scene, the document's camera while the IPR looks through
  # another, Cinema 4D's names, the baked picture packed, the file rendered in a plain Blender as the IPR shows it, the
  # status line, a paused IPR's older scene said.
  @{ Name = "export_blend_window"; Window = $true; CleanPrefs = $true; Settings = @{ g_cyclesRenderIprTest = "true"; g_cyclesRenderBlender = $Blender }
     Covers = @("${P}scene/blend_export.*", "${P}scene/scene_writer.*", "${P}ipr/ipr_dialog.*", "${P}ipr/ipr_controller.*", "${P}ipr/ipr_worker.*",
                "${P}ipr/ipr_testhook.*", "${P}session/bridge_client.*", "${P}session/json.*", "${B}export/*", "tests/bridge/blend_check.py", "tests/c4d/harness/*") },
  # No g_cyclesRenderBlender: the Blender is the one the Preferences page holds; detection looks in an
  # empty folder (g_cyclesRenderBlenderSearch), so this machine's Blenders are not found. The supported
  # one it renders with at one point comes as CYCLESRENDER_TEST_BLENDER, which Cinema 4D does not read.
  @{ Name = "blender_missing_window"; Window = $true; CleanPrefs = $true
     Settings = @{ g_cyclesRenderIprTest = "true"; g_cyclesRenderBlenderSearch = (Join-Path $out "no_blender_here"); CYCLESRENDER_TEST_BLENDER = $Blender }
     Covers = @("${P}prefs/settings.*", "${P}prefs/prefs_page.*", "${P}session/blender_install.*", "${P}session/blender_process.*", "${P}ipr/ipr_controller.*",
                "${P}ipr/ipr_worker.*", "${P}ipr/ipr_dialog.*", "${P}ipr/ipr_image_area.*", "${P}materials/material_preview.*", "${P}nodespace/cycles_nodespace.*",
                "${P}videopost/cycles_videopost.*", "${B}main.py", "tests/c4d/harness/*") },
  # The viewport IPR (0.4.0): the menus "Cycles" (main menu bar, views' menu bar), the command "Viewport IPR" started and
  # stopped by CallCommand, the picture in the view (read as presented and captured with PrintWindow, no input) against the
  # window's picture of the same frame, the camera, a scene change, the view's size and scale, pause, engine and pass, window
  # and view without a restart, stop leaving the view as it was, the Preferences' switch off drawing nothing, the cost per
  # frame; it ends rendering in the view, and a crash at the quit fails it (QuitClean).
  # The viewport IPR is switched off in a released build since 0.4.0: the test switches it on (g_cyclesRenderViewportIpr).
  @{ Name = "viewport_ipr_window"; Window = $true; CleanPrefs = $true; QuitClean = $true; Settings = @{ g_cyclesRenderIprTest = "true"; g_cyclesRenderViewportIpr = "true"; g_cyclesRenderBlender = $Blender }
     Covers = @("${P}ipr/viewport_*", "${P}ipr/ipr_follow.*", "${P}ipr/ipr_scenehook.*", "${P}ipr/ipr_dialog.*", "${P}ipr/ipr_controller.*",
                "${P}session/frame_watcher.*", "${P}plugin_menu.*", "${P}materials/baked_files.*", "${P}prefs/*", "${P}sdk_compat.h", "${P}main.cpp",
                "${R}description/prefscyclesrender.*", "${R}strings_en-US/description/prefscyclesrender.str", "tests/c4d/lib/capture_window.ps1", "tests/c4d/harness/*") },
  # The user's template scene (new.c4d, saved by Cinema 4D 2024 so that every version reads it) is in
  # the preferences folder before the start: Cinema 4D reads it only then.
  @{ Name = "default_engine_window"; Window = $true; CleanPrefs = $true; Settings = @{ g_cyclesRenderIprTest = "true"; g_cyclesRenderBlender = $Blender }
     PrefsFiles = @{ "new.c4d" = "tests\scenes\templates\new_cycles_render.c4d" }
     Covers = @("${P}prefs/settings.*", "${P}prefs/prefs_page.*", "${R}description/prefscyclesrender.*", "${R}strings_en-US/description/prefscyclesrender.str",
                "${P}videopost/cycles_videopost.*", "${P}videopost/render_settings_map.*", "${P}ipr/ipr_dialog.*", "${P}ipr/ipr_controller.*",
                "tests/scenes/templates/*", "tests/c4d/harness/*") }
)

# Everybody's files: a change in one of them runs the core set (and the tests that cover the file
# as well). The core set is enough because every other test reaches its own part through the same
# code these exercise: test_protocol and session_selftest the framing, the handshake and the start
# and end of Blender from both sides (session/, platform/, protocol.py, main.py); test_render and
# test_scene the bridge's request handlers and the final driver with the common builders
# (server.py, final/, scene/common.py, objects.py); test_viewport and ipr the second run loop,
# the frame block and the delta sync of the IPR (scene_writer's SyncState, frame_reader/watcher);
# traversal the scene walk that decides what renders (scene_exporter); coords, lights and
# materials a final frame through the videopost with the three things every scene has, placed
# geometry, a light and a material, against the Standard renderer (cycles_videopost, coords,
# parameters.h, material_export, prefs/settings: the Blender path); sequence one Blender for a
# sequence and only the changes sent; golden whole saved scenes against stored pictures. What it
# does not reach is left to the full run before a release. sdk_compat.h and the build script hold what
# differs between the Cinema 4D versions: run the core set in each version the change concerns
# (-C4D), and the whole baseline in all of them before a major release.
$coreFiles = @(
  "${P}main.cpp", "${P}ids.h", "${P}version.h", "${P}sdk_compat.h","${P}scene/scene_exporter.*", "${P}scene/scene_writer.*", "${P}scene/parameters.h",
  "${P}scene/coords.*", "${P}session/*", "${P}platform/socket*", "${P}platform/shared_memory*", "${P}platform/environment*",
  "${P}prefs/settings.*", "${P}videopost/cycles_videopost.*", "${P}materials/material_export.*",
  "plugin/cyclesrender/project/*", "${R}c4d_symbols.h", "${R}strings_en-US/c4d_strings.str",
  "${B}main.py", "${B}server.py", "${B}protocol.py", "${B}errors.py", "${B}__init__.py", "${B}scene/__init__.py", "${B}scene/common.py",
  "${B}scene/objects.py", "${B}final/__init__.py", "${B}render/__init__.py", "${B}viewport/__init__.py",
  "tools/build_plugin.ps1", "tests/c4d/lib/*", "tests/c4d/c4dpy_runner.py", "tests/c4d/run_c4d_test.ps1", "tests/c4d/harness/*",
  "tests/bridge/client.py", "tests/bridge/scenes.py", "tests/bridge/frames.py"
)
$coreSet = @("test_protocol", "test_render", "test_scene", "test_viewport", "session_selftest", "traversal", "coords", "lights", "materials", "sequence", "golden", "ipr")
# The smoke test every run of -Changed includes (about a minute): the protocol, the session, one
# render against the Standard renderer.
$alwaysRun = @("test_protocol", "session_selftest", "coords")
# Files the map knows and that need no test of their own: what they are, and why. Smoke: the
# always-run set is enough for it; otherwise nothing runs for it.
$noTests = @(
  @{ Pattern = "*.md"; Why = "a document" }, @{ Pattern = "docs/*"; Why = "a document" }, @{ Pattern = "internal/*"; Why = "working notes" },
  @{ Pattern = "LICENSE"; Why = "a document" }, @{ Pattern = "bridge/LICENSE"; Why = "a document" }, @{ Pattern = "examples/*"; Why = "an example scene for users; no test opens it" },
  @{ Pattern = ".gitignore"; Why = "not code" }, @{ Pattern = "references/*"; Why = "read-only reference material" },
  @{ Pattern = "tools/make_release.ps1"; Why = "the release script checks its packages itself" },
  @{ Pattern = "tools/make_example_scene.py"; Why = "makes the example scene; no test opens it" },
  @{ Pattern = "tools/run_tests.ps1"; Why = "this script: the always-run set exercises it"; Smoke = $true },
  @{ Pattern = "tests/c4d/show_*.py"; Why = "a script for screenshots by hand, not in the baseline" },
  @{ Pattern = "tests/c4d/noop.py"; Why = "a script run by hand, not in the baseline" }, @{ Pattern = "tests/c4d/check_plugins.py"; Why = "a script run by hand, not in the baseline" },
  @{ Pattern = "tests/c4d/prefs_page.py"; Why = "a script run by hand, not in the baseline" }, @{ Pattern = "tests/c4d/ipr_window.py"; Why = "a script run by hand, not in the baseline" },
  @{ Pattern = "tests/c4d/viewport_render.py"; Why = "a script run by hand, not in the baseline" }, @{ Pattern = "tests/c4d/pyro.py"; Why = "not in the baseline (failing, see its first comment)" },
  @{ Pattern = "tests/c4d/measure_c4d_lights.py"; Why = "a measurement run by hand, not in the baseline" },
  @{ Pattern = "plugin/cyclesrender/source/nodegraph_panel/*"; Why = "the node graph panel has no test in the baseline: it measures and checks itself with g_cyclesRenderNodeGraphMeasure, docs/development.md"; Smoke = $true },
  @{ Pattern = "plugin/cyclesrender/source/platform/window_paint*"; Why = "used by the node graph panel's measurement only"; Smoke = $true },
  @{ Pattern = "tests/README*"; Why = "a document" }
)

function Test-Like($file, $patterns) { foreach ($pattern in $patterns) { if ($file -like $pattern) { return $true } }; return $false }

# Tests on hold (field OnHold, the reason) are in no run: not the baseline, not -Changed, not -Only.
# A changed file that only they cover runs nothing and says so. To take one back in, remove the field.
$onHold = @($bridgeTests + $c4dTests | Where-Object { $_.OnHold })
$bridgeTests = @($bridgeTests | Where-Object { -not $_.OnHold })
$c4dTests = @($c4dTests | Where-Object { -not $_.OnHold })
if ($onHold.Count) { Write-Output ("on hold, not run: {0}" -f (($onHold | ForEach-Object { "$($_.Name) ($($_.OnHold))" }) -join ", ")) }

$allTests = @($bridgeTests | ForEach-Object { $_.Name }) + @($c4dTests | ForEach-Object { $_.Name })
foreach ($name in $Only) {
  $held = @($onHold | Where-Object { $_.Name -eq $name })
  if ($held.Count) { Write-Output "-Only: the test '$name' is on hold ($($held[0].OnHold)). Remove its OnHold field in tools\run_tests.ps1 to run it."; exit 1 }
  if ($allTests -notcontains $name) { Write-Output "-Only: there is no test '$name'. Tests: $($allTests -join ', ')"; exit 1 }
}

# --- -Changed: choose the tests from what differs from the last commit ------------------------------
$chosen = @()
if ($Changed) {
  if ($Files.Count) {
    $changedFiles = @($Files | ForEach-Object { $_.Replace("\", "/") })
    Write-Output ("-Changed -Files: as if {0} file(s) had changed" -f $changedFiles.Count)
  }
  else {
    $changedFiles = @(git diff --name-only HEAD) + @(git ls-files --others --exclude-standard)
    # tests\ is not in git: its files count as changed when written after the last commit was made.
    $committed = [DateTimeOffset]::Parse((git log -1 --format=%cI)).LocalDateTime
    $changedFiles += @(Get-ChildItem tests -Recurse -File -ErrorAction SilentlyContinue |
      Where-Object { $_.LastWriteTime -gt $committed -and $_.FullName -notmatch "\\__pycache__\\" } |
      ForEach-Object { $_.FullName.Substring("$repo".Length + 1).Replace("\", "/") })
    $changedFiles = @($changedFiles | Where-Object { $_ } | Sort-Object -Unique)
    Write-Output ("-Changed: {0} file(s) differ from the last commit ({1})" -f $changedFiles.Count, (git log -1 --format="%h %s"))
  }
  $needsTests = $false
  $coreUsed = $false
  foreach ($file in $changedFiles) {
    $why = @()
    $own = [IO.Path]::GetFileNameWithoutExtension($file)
    $isTestScript = ($file -like "tests/c4d/*.py" -or $file -like "tests/bridge/*.py") -and $file -notlike "tests/*/*/*"
    $tests = @()
    if ($isTestScript -and $allTests -contains $own) { $tests += $own; $why += "the test itself" }
    $covering = @($bridgeTests + $c4dTests | Where-Object { Test-Like $file $_.Covers } | ForEach-Object { $_.Name })
    if ($covering.Count) { $tests += $covering; $why += "covered by " + ($covering -join ", ") }
    if (Test-Like $file $coreFiles) { $tests += $coreSet; $why += "everybody's file: the core set"; $coreUsed = $true }
    $held = @($onHold | Where-Object { (Test-Like $file $_.Covers) -or ($isTestScript -and $_.Name -eq $own) } | Select-Object -First 1)
    if (-not $tests.Count -and $held.Count) {
      Write-Output ("  {0}: nothing to run (its test {1} is on hold: {2})" -f $file, $held[0].Name, $held[0].OnHold)
      continue
    }
    $known = @($noTests | Where-Object { $file -like $_.Pattern } | Select-Object -First 1)
    if (-not $tests.Count -and $known.Count) {
      if ($known[0].Smoke) { $needsTests = $true; Write-Output ("  {0}: the always-run set ({1})" -f $file, $known[0].Why) }
      else { Write-Output ("  {0}: nothing to run ({1})" -f $file, $known[0].Why) }
      continue
    }
    $needsTests = $true
    if (-not $tests.Count) {
      $tests = $coreSet; $coreUsed = $true
      Write-Output ("  {0}: NOT IN THE MAP; runs the core set. Add it to the map in tools\run_tests.ps1" -f $file)
    }
    else {
      $tests = @($tests | Select-Object -Unique)
      Write-Output ("  {0}: {1}" -f $file, ($why -join "; "))
    }
    $chosen += $tests
  }
  if ($coreUsed) { Write-Output ("  the core set: {0}" -f ($coreSet -join ", ")) }
  if ($needsTests) {
    Write-Output ("  always run: {0}" -f ($alwaysRun -join ", "))
    $chosen += $alwaysRun
  }
  $chosen += $Only
  $chosen = @($allTests | Where-Object { $chosen -contains $_ })   # in the order of the baseline
  if (-not $chosen.Count) {
    Write-Output "Nothing to run: no change that a test checks."
    exit 0
  }
  Write-Output ("chosen: {0} test(s): {1}" -f $chosen.Count, ($chosen -join ", "))
}
elseif ($Only.Count) { $chosen = $Only }
elseif ($Tier -ne "release") {
  # A tier (field Tier of the map): "smoke" is in the smoke tier and the version set, "versions" in the version set.
  $chosen = @($bridgeTests + $c4dTests | Where-Object { $_.Tier -eq "smoke" -or ($Tier -eq "versions" -and $_.Tier -eq "versions") } | ForEach-Object { $_.Name })
  Write-Output ("tier '{0}': {1} test(s)" -f $Tier, $chosen.Count)
}

function Wanted($name) { return ($chosen.Count -eq 0 -and -not $Changed) -or ($chosen -contains $name) }
# What this run is, for the time record: the baseline, a tier, -Changed, or the tests named.
$runSelection = if ($Changed) { "changed" } elseif ($Only.Count) { "only" } elseif ($Tier -ne "release") { $Tier } else { "baseline" }

# --- the starts of Cinema 4D --------------------------------------------------------------------------
# Tests with the same start settings share a start, in the order of the list; a test whose verdict
# needs the end of the session (GoneAfter) comes last in its start. Window tests start alone.
# The start settings of a test: its own (field Settings) and, for a c4dpy test, the kept final Blender
# (g_cyclesRenderKeepBlender: one Blender serves the render jobs of a start, each job clearing the scene and
# sending every setting) unless the test needs a fresh one per job (field FreshBlender, the reason) or the run
# asks for the old way (-FreshBlender).
function Get-StartSettings($test) {
  $settings = if ($test.Settings) { $test.Settings.Clone() } else { @{} }
  if (-not $test.Window -and -not $test.FreshBlender -and -not $FreshBlender) { $settings.g_cyclesRenderKeepBlender = "true" }
  return $settings
}
$groups = [ordered]@{}
# Tests whose file (field Needs) is missing: left out of every start and reported as skipped below.
$needsMissing = @()
foreach ($test in $c4dTests) {
  if (-not (Wanted $test.Name)) { continue }
  if ($test.Needs -and -not (Test-Path $test.Needs)) { $needsMissing += $test; continue }
  $settings = Get-StartSettings $test
  $label = @($settings.Keys | Sort-Object | ForEach-Object { "$($_)=$($settings[$_])" }) -join " "
  # Window tests start alone; with -ShareWindowStart they share a start of the regular Cinema 4D as c4dpy tests
  # share theirs, unless they need one of their own (field OwnStart, the reason; files in the preferences folder
  # before the start, PrefsFiles).
  # Octane's tests (field Octane) share starts only with each other: only they pay for loading Octane. X-Particles' the same.
  $key = if ($Alone -or $test.OwnStart -or $test.PrefsFiles -or ($test.Window -and -not $ShareWindowStart)) { "alone:" + $test.Name }
         elseif ($test.Window) { "window:" + $label + "|" + [bool]$test.CleanPrefs + "|" + [bool]$test.Octane + "|" + [bool]$test.XParticles }
         else { "start:" + $label + "|" + $test.ExpectLog + "|" + [bool]$test.CleanPrefs + "|" + [bool]$test.Octane + "|" + [bool]$test.XParticles }
  if (-not $groups.Contains($key)) { $groups[$key] = @() }
  $groups[$key] += $test
}
$starts = @()
foreach ($key in $groups.Keys) {
  $members = @($groups[$key] | Where-Object { -not $_.GoneAfter }) + @($groups[$key] | Where-Object { $_.GoneAfter })
  $first = $members[0]
  $settings = Get-StartSettings $first
  $words = @()
  foreach ($pair in @(("g_cyclesRenderIprTest", "ipr"), ("g_cyclesRenderCapture", "capture"), ("g_cyclesRenderNativeMaterial", "native"),
                      ("g_cyclesRenderDumpFile", "dump"), ("g_cyclesRenderSelfTest", "selftest"), ("g_cyclesRenderLogCalls", "logcalls"))) {
    if ($settings.ContainsKey($pair[0])) { $words += $pair[1] }
  }
  if ($first.Octane) { $words += "octane" }
  if ($first.XParticles) { $words += "xparticles" }
  $name = if ($members.Count -eq 1) { $first.Name } else { $(if ($first.Window) { "window_" } else { "start_" }) + $(if ($words.Count) { $words -join "_" } else { "plain" }) }
  $starts += [pscustomobject]@{ Name = $name; Tests = $members; Settings = $settings }
}

if ($DryRun) {
  if ($Changed -or $Only.Count -or $Tier -ne "release") { Write-Output ("bridge tests: {0}" -f (@($bridgeTests | Where-Object { Wanted $_.Name } | ForEach-Object { $_.Name }) -join ", ")) }
  foreach ($start in $starts) {
    $shown = @($start.Settings.Keys | Sort-Object | ForEach-Object { "$($_)=$($start.Settings[$_])" }) -join " "
    Write-Output ("start '{0}' ({1}): {2}" -f $start.Name, $(if ($shown) { $shown } else { "no settings" }), (($start.Tests | ForEach-Object { $_.Name }) -join ", "))
  }
  exit 0
}

# The bridge tests are Python scripts. A command that does not exist leaves $LASTEXITCODE as it was, and a test that
# never ran would count as passed; the "python" Windows brings only opens the Store, and ends with an error.
if (@($bridgeTests | Where-Object { Wanted $_.Name }).Count) {
  $pythonWorks = $false
  if (Get-Command python -CommandType Application -ErrorAction SilentlyContinue) {
    python -c "import sys" *> $null
    $pythonWorks = $LASTEXITCODE -eq 0
  }
  if (-not $pythonWorks) { Write-Output "Python was not found: the bridge tests need a python on the PATH that runs. Nothing was run."; exit 1 }
}

# The user may have a Blender of their own open; only processes that appear during the run count.
$blenderBefore = @(Get-Process blender -ErrorAction SilentlyContinue | ForEach-Object { $_.Id })
$blenderVersion = (& $Blender --version 2>$null | Select-Object -First 1)
Write-Output ("Blender: {0} ({1})" -f $blenderVersion, $Blender)
Write-Output ("{0} ({1}), plugin from {2}" -f $c4dVersion, $C4D, $plugins)
if ($foreignModules.Count) { Write-Output ("left out of every start, installed into that Cinema 4D: {0}" -f ($foreignModules -join ", ")) }
if (-not $c4dPython) { Write-Output "$c4dVersion has no Python runtime ($C4D\resource\modules\python\libs is missing): c4dpy ends at start and the test harness cannot load, so no Cinema 4D test can run. Repair or reinstall that Cinema 4D." }

# --- where the time goes ----------------------------------------------------------------------------
# The runner's phases (build, bridge tests, starting and quitting Cinema 4D) and, inside the Cinema 4D
# tests, the scripts' own (tests\c4d\lib\crrun.py, "phases": reference renders, our renders, the IPR,
# the rest). The reference phases are the renders of Cinema 4D's renderers and Redshift.
$scriptPhases = @("standard", "physical", "redshift", "octane", "stored_references", "cycles", "eevee", "ipr", "other_render", "rest")
$referencePhases = @("standard", "physical", "redshift", "octane")
$runPhases = [ordered]@{ build = 0.0; bridge_tests = 0.0; c4dpy_starts = 0.0; window_starts = 0.0 }
foreach ($phase in $scriptPhases) { $runPhases[$phase] = 0.0 }

# The phases of one Cinema 4D test from its result file, as a hashtable (empty without a result).
function Read-Phases($name) {
  $phases = @{}
  $file = Join-Path $out "$name.result.json"
  if (-not (Test-Path $file)) { return $phases }
  try { $result = Get-Content $file -Raw | ConvertFrom-Json } catch { return $phases }
  if ($result.phases) { foreach ($property in $result.phases.PSObject.Properties) { $phases[$property.Name] = [double]$property.Value } }
  if ($result.counts) { foreach ($property in $result.counts.PSObject.Properties) { $phases["count_" + $property.Name] = [int]$property.Value } }
  return $phases
}

# A test that cannot run on this machine (an Octane test without Octane, an X-Particles test without X-Particles): skipped,
# neither passed nor failed.
function Add-Skipped($name, $why) {
  $script:results += [pscustomobject]@{ Test = $name; Result = "skipped"; Seconds = 0; Exact = 0.0; Phases = $null; Kind = "skipped"; Note = $why }
  Write-Output ("{0,-22} skipped: {1}" -f $name, $why)
}

function Add-Result($name, $passed, $seconds, $note = "", $phases = $null, $kind = "") {
  $script:results += [pscustomobject]@{ Test = $name; Result = $(if ($passed) { "passed" } else { "FAILED" }); Seconds = [int]$seconds
                                        Exact = [double]$seconds; Phases = $phases; Kind = $kind; Note = $note }
  $split = ""
  if ($phases -and $seconds -ge 20) {
    $reference = 0.0; foreach ($phase in $referencePhases) { if ($phases[$phase]) { $reference += $phases[$phase] } }
    $ours = 0.0; foreach ($phase in @("cycles", "eevee")) { if ($phases[$phase]) { $ours += $phases[$phase] } }
    $split = " [references {0:N0} s, ours {1:N0} s, ipr {2:N0} s]" -f $reference, $ours, $(if ($phases.ipr) { $phases.ipr } else { 0 })
  }
  Write-Output ("{0,-22} {1} ({2:N0} s){3}{4}" -f $name, $(if ($passed) { "passed" } else { "FAILED" }), $seconds, $split, $note)
}

$buildSeconds = 0
if (-not $SkipBuild) {
  $watch = [Diagnostics.Stopwatch]::StartNew()
  & (Join-Path $PSScriptRoot "build_plugin.ps1") -Version $c4dYear @buildWith *> (Join-Path $out "build.log")
  # The exit code alone is not trusted: a build that fell back on old project files can end with 0.
  $built = ($LASTEXITCODE -eq 0) -and (Test-Path "$plugins\cyclesrender\cyclesrender.xdl64") -and
    -not (Select-String -Path (Join-Path $out "build.log") -Pattern "error C\d+|error :|LNK\d+|CMake Error" -Quiet)
  $buildSeconds = $watch.Elapsed.TotalSeconds
  $runPhases.build = $buildSeconds
  Add-Result "build ($c4dYear)" $built $buildSeconds -kind "build"
  if (-not $built) { Write-Output "see $out\build.log"; exit 1 }
}

# One bridge test; $extra is added to its line (a second run says so).
function Invoke-BridgeTest($test, $extra = "") {
  $watch = [Diagnostics.Stopwatch]::StartNew()
  # A bridge test that also starts Cinema 4D (field C4D; 0.4.0: Blender's export to a .c4d): the installation under test,
  # the build's plugin folder, a preferences folder of its own and what every Cinema 4D of the runner is started with.
  if ($test.C4D) {
    $prefs = Join-Path $out "prefs_$($test.Name)_$c4dYear"
    New-PrefsFolder $prefs
    $env:CYCLESRENDER_TEST_C4D = $C4D
    $env:CYCLESRENDER_TEST_PLUGINS = (Resolve-Path $plugins).Path
    $env:CYCLESRENDER_TEST_C4D_PREFS = $prefs
    $env:CYCLESRENDER_TEST_C4D_ARGUMENTS = $(if ($foreignModules.Count) { "g_moduleNegatives=" + ($foreignModules -join ";") } else { "" })
  }
  $global:LASTEXITCODE = 1   # until the test has said otherwise
  python "tests\bridge\$($test.Name).py" $Blender *> (Join-Path $out "$($test.Name).txt")
  if ($test.C4D) { Remove-Item Env:\CYCLESRENDER_TEST_C4D, Env:\CYCLESRENDER_TEST_PLUGINS, Env:\CYCLESRENDER_TEST_C4D_PREFS, Env:\CYCLESRENDER_TEST_C4D_ARGUMENTS -ErrorAction SilentlyContinue }
  $runPhases.bridge_tests += $watch.Elapsed.TotalSeconds
  Add-Result $test.Name ($LASTEXITCODE -eq 0) $watch.Elapsed.TotalSeconds $extra -kind "bridge"
}

foreach ($test in $bridgeTests) {
  if (-not (Wanted $test.Name)) { continue }
  Invoke-BridgeTest $test
}

# One start of Cinema 4D (c4dpy, or the regular application for window tests) with its tests; $extra is
# added to each test's line (a second run says so).
function Invoke-C4DStart($start, $extra = "") {
  if (-not $c4dPython) {
    foreach ($test in $start.Tests) { Add-Result $test.Name $false 0 " - not run: $c4dVersion has no Python runtime" }
    return
  }
  $first = $start.Tests[0]
  $settings = $start.Settings.Clone()
  if ($foreignModules.Count) { $settings.g_moduleNegatives = $foreignModules -join ";" }
  # The stored reference pictures (tests\c4d\lib\refstore.py): replaced, or not used at all.
  if ($RefreshReferences) { $settings.CYCLESRENDER_REFRESH_REFERENCES = "1" }
  elseif (-not $StoredReferences) { $settings.CYCLESRENDER_NO_STORED_REFERENCES = "1" }
  # Never handed to a Cinema 4D of the same version that is already open (the user's): c4dpy too (0.4.0; the window tests
  # had it from tests\c4d\run_c4d_test.ps1 before).
  if (-not $settings.ContainsKey("g_allowParallelInstance")) { $settings.g_allowParallelInstance = "true" }
  foreach ($key in @($settings.Keys)) {
    if ($settings[$key] -ne "<file>") { continue }
    # A file of this start: gone before it begins (the runner also empties it before every test).
    $settings[$key] = Join-Path $out "$($start.Name)_$($key -replace '^g_cyclesRender', '').txt".ToLower()
    Remove-Item $settings[$key] -ErrorAction SilentlyContinue
  }
  if ($first.CleanPrefs) {
    $prefs = Join-Path $out "prefs_$($start.Name)"
    New-PrefsFolder $prefs -Fresh
    $settings.g_prefsPath = $prefs
    # Files a test needs in its preferences folder before Cinema 4D starts (PrefsFiles: name in the
    # folder = file of the repository), such as the user's template scene new.c4d, read only at start.
    if ($first.PrefsFiles) { foreach ($name in $first.PrefsFiles.Keys) { Copy-Item $first.PrefsFiles[$name] (Join-Path $prefs $name) } }
  }
  elseif (-not $first.Window) {
    # c4dpy: one preferences folder per version, kept between runs like c4dpy's own; one of its own with Octane, which writes
    # its log (c4doctanelog.txt) into it, and one with X-Particles.
    $prefs = Join-Path $out ("prefs_c4dpy_$c4dYear" + $(if ($first.Octane) { "_octane" } else { "" }) + $(if ($first.XParticles) { "_xparticles" } else { "" }))
    New-PrefsFolder $prefs
    $settings.g_prefsPath = $prefs
  }
  if ($start.Tests.Count -gt 1) {
    $shown = @($start.Settings.Keys | Sort-Object | ForEach-Object { "$($_)=$($start.Settings[$_])" }) -join " "
    Write-Output ("-- one start of c4dpy ({0}), in this order: {1}" -f $(if ($shown) { $shown } else { "no settings" }), (($start.Tests | ForEach-Object { $_.Name }) -join ", "))
  }
  $summary = Join-Path $out "$($start.Name).summary.json"
  Remove-Item $summary -ErrorAction SilentlyContinue
  $modules = @($plugins) + @(if ($first.Octane) { $octaneFolder }) + @(if ($first.XParticles) { $xpFolder })
  $arguments = @{ Headless = (-not $first.Window); Script = @($start.Tests | ForEach-Object { "tests\c4d\$($_.Name).py" }); ModulePath = $modules
                  TimeoutSec = 600; Settings = $settings; Name = $start.Name; SummaryFile = $summary; Blender = $Blender; C4D = $c4dExe; C4DPy = $c4dPy }
  if ($first.ExpectLog) { $arguments.ExpectLog = $first.ExpectLog; $arguments.LogPattern = "Cycles Render self-test" }
  $watch = [Diagnostics.Stopwatch]::StartNew()
  & "tests\c4d\run_c4d_test.ps1" @arguments *> (Join-Path $out "$($start.Name).txt")
  $wall = $watch.Elapsed.TotalSeconds
  $verdicts = if (Test-Path $summary) { @((Get-Content $summary -Raw | ConvertFrom-Json).scripts) } else { @() }
  $scriptSeconds = 0.0
  $scriptOwn = 0.0
  foreach ($test in $start.Tests) {
    $verdict = @($verdicts | Where-Object { $_.name -eq $test.Name })
    # No verdict at all: the runner itself failed. That never counts as passed.
    $passed = $verdict.Count -eq 1 -and [bool]$verdict[0].passed
    $seconds = if ($verdict.Count -eq 1) { [double]$verdict[0].seconds } else { 0 }
    if ($start.Tests.Count -eq 1) { $seconds = $wall }   # alone: the whole start, as before
    $scriptSeconds += $seconds
    $note = ""
    if ($verdict.Count -eq 1 -and -not $verdict[0].passed) { $note = " - $($verdict[0].reason)" }
    if ($verdict.Count -eq 1 -and $verdict[0].start -ne $start.Name) { $note += " (run alone after its start ended early)" }
    if ($passed -and $test.QuitClean) {
      # A crash after the result (at Cinema 4D's quit) leaves the verdict standing: the log tells.
      $log = Join-Path $out "$($start.Name).c4d.log"
      $console = Join-Path $out "$($start.Name).txt"
      if ((Test-Path $log) -and (Select-String -Path $log -Pattern "application crashed" -Quiet)) {
        $passed = $false
        $note = " - Cinema 4D crashed (its log: $log)"
      }
      elseif ((Test-Path $console) -and (Select-String -Path $console -Pattern "did not quit by itself" -Quiet)) {
        $passed = $false
        $note = " - Cinema 4D did not quit by itself after the test and was stopped"
      }
    }
    if ($passed -and $test.GoneAfter) {
      $folder = (Get-Content (Join-Path $out "$($test.Name).result.json") -Raw | ConvertFrom-Json).notes.session_folder_to_be_gone_after_exit
      $passed = [bool]$folder -and -not (Test-Path $folder)
      if (-not $passed) { $note = " - the session folder is still there after the end: $folder"; Add-Content (Join-Path $out "$($start.Name).txt") "the session folder is still there after the end: $folder" }
    }
    $phases = Read-Phases $test.Name
    $own = if ($verdict.Count -eq 1) { [double]$verdict[0].seconds } else { 0.0 }
    if ($phases.Count) { foreach ($phase in $scriptPhases) { if ($phases[$phase]) { $runPhases[$phase] += $phases[$phase] } } }
    else { $runPhases.rest += $own }
    $scriptOwn += $own
    Add-Result $test.Name $passed $seconds ($note + $extra) $phases $(if ($first.Window) { "window" } else { "c4dpy" })
  }
  # Starting and quitting Cinema 4D, and the resets between scripts: the start's wall time less the scripts'.
  $overhead = [math]::Max(0.0, $wall - $scriptOwn)
  if ($first.Window) { $runPhases.window_starts += $overhead } else { $runPhases.c4dpy_starts += $overhead }
  if ($start.Tests.Count -gt 1) { Write-Output ("   start '{0}': {1:N0} s in all, {2:N0} s of them starting and quitting Cinema 4D and between tests; output in {0}.txt" -f $start.Name, $wall, ($wall - $scriptSeconds)) }
}

foreach ($test in $needsMissing) { Add-Skipped $test.Name "$($test.Needs) not found (made by hand, kept on the developer's machine)" }
foreach ($start in $starts) {
  if ($start.Tests[0].Octane -and -not $octaneThere) {
    foreach ($test in $start.Tests) { Add-Skipped $test.Name "Octane not found (no c4doctane-$c4dYear.xdl64 in $octaneFolder)" }
    continue
  }
  if ($start.Tests[0].XParticles -and -not $xpThere) {
    foreach ($test in $start.Tests) { Add-Skipped $test.Name "X-Particles not found (no $xpFolder\INSYDIUM in this Cinema 4D's installation)" }
    continue
  }
  Invoke-C4DStart $start
}
$secondRuns = @()

# A test that failed and depends on timing (field Retry, the reason) runs once more, alone; it then counts as
# passed and says so. Never for any other test: a failure of those is a result.
foreach ($failure in @($results | Where-Object { $_.Result -eq "FAILED" -and $_.Kind -ne "build" })) {
  $test = @($bridgeTests + $c4dTests | Where-Object { $_.Name -eq $failure.Test -and $_.Retry })
  if (-not $test.Count) { continue }
  $test = $test[0]
  Write-Output ("{0} failed and depends on timing ({1}): it runs once more, alone" -f $test.Name, $test.Retry)
  $script:results = @($results | Where-Object { -not [object]::ReferenceEquals($_, $failure) })
  $extra = " - second run, alone (the first failed{0})" -f $failure.Note
  if ($failure.Kind -eq "bridge") { Invoke-BridgeTest $test $extra }
  else {
    $settings = Get-StartSettings $test
    Invoke-C4DStart ([pscustomobject]@{ Name = $test.Name; Tests = @($test); Settings = $settings }) $extra
  }
  if ($results[-1].Result -eq "passed") { $secondRuns += $test.Name }
}
if ($secondRuns.Count) { Write-Output ("passed on a second run (timing-dependent, field Retry): {0}" -f ($secondRuns -join ", ")) }

# Of those that appeared since, a Blender whose command line names neither the bridge, the repository nor the tests' output
# folder is not the tests': the user's own, opened during the run. It is named and not counted. (One whose command line
# cannot be read is counted.)
$left = 0
foreach ($process in @(Get-Process blender -ErrorAction SilentlyContinue | Where-Object { $blenderBefore -notcontains $_.Id })) {
  $line = [string](Get-CimInstance Win32_Process -Filter "ProcessId = $($process.Id)" -ErrorAction SilentlyContinue).CommandLine
  $ours = -not $line -or $line -like "*c4d_bridge*" -or $line.Replace("/", "\").ToLower().Contains("$repo".ToLower()) -or $line.Replace("/", "\").ToLower().Contains($out.ToLower())
  if ($ours) { $left += 1 } else { Write-Output "a Blender opened during the run, not by the tests as far as its command line tells: process $($process.Id), $line" }
}
Write-Output "blender processes left running by the tests: $left"
$failed = @($results | Where-Object { $_.Result -eq "FAILED" })
$skipped = @($results | Where-Object { $_.Result -eq "skipped" })
$total = $runWatch.Elapsed.TotalSeconds

# The time by phase, the slowest tests, and the record of this run (reported only, never a failure).
Write-Output "--- where the time went"
$accounted = 0.0
foreach ($phase in $runPhases.Keys) {
  if ($runPhases[$phase] -lt 0.5) { continue }
  $accounted += $runPhases[$phase]
  Write-Output ("  {0,-18} {1,6:N0} s {2,5:N1} %" -f $phase, $runPhases[$phase], (100.0 * $runPhases[$phase] / [math]::Max(1.0, $total)))
}
Write-Output ("  {0,-18} {1,6:N0} s {2,5:N1} %" -f "runner itself", [math]::Max(0.0, $total - $accounted), (100.0 * [math]::Max(0.0, $total - $accounted) / [math]::Max(1.0, $total)))
$tested = @($results | Where-Object { $_.Kind -ne "build" -and $_.Kind -ne "skipped" })
if ($tested.Count) {
  Write-Output "--- the ten slowest tests"
  foreach ($one in @($tested | Sort-Object Exact -Descending | Select-Object -First 10)) {
    $parts = @()
    if ($one.Phases) { foreach ($phase in $scriptPhases) { if ($one.Phases[$phase] -ge 1) { $parts += ("{0} {1:N0}" -f $phase, $one.Phases[$phase]) } } }
    Write-Output ("  {0,-24} {1,5:N0} s  {2}" -f $one.Test, $one.Exact, ($parts -join ", "))
  }
}
# The history: one line per run, kept locally in tests\history (git-ignored with tests\). A test's own time
# leaves out the reference renders (a run that renders references anew is not slower for that).
$historyFile = Join-Path $repo "tests\history\runs.jsonl"
$blenderShort = if ($blenderVersion -match '(\d+\.\d+)') { $Matches[1] } else { $blenderVersion }
function Get-OwnSeconds($one) {
  $own = $one.Exact
  if ($one.Phases) { foreach ($phase in $referencePhases) { if ($one.Phases[$phase]) { $own -= $one.Phases[$phase] } } }
  return [math]::Round($own, 1)
}
$earlier = @()
if (Test-Path $historyFile) {
  $earlier = @(Get-Content $historyFile | ForEach-Object { try { $_ | ConvertFrom-Json } catch { $null } } |
    Where-Object { $_ -and $_.c4d_year -eq $c4dYear -and $_.blender -eq $blenderShort })
}
$slower = @()
foreach ($one in $tested) {
  if ($one.Result -ne "passed") { continue }
  $before = @($earlier | ForEach-Object { $_.tests.($one.Test) } | Where-Object { $_ -and $_.ok } | ForEach-Object { [double]$_.own } | Sort-Object)
  if ($before.Count -lt 3) { continue }
  $median = if ($before.Count % 2) { $before[[int](($before.Count - 1) / 2)] } else { ($before[$before.Count / 2 - 1] + $before[$before.Count / 2]) / 2 }
  $own = Get-OwnSeconds $one
  if ($own -gt 1.5 * $median -and $own - $median -gt 10) { $slower += ("  {0}: {1:N0} s without reference renders, its median {2:N0} s over {3} earlier runs" -f $one.Test, $own, $median, $before.Count) }
}
if ($slower.Count) { Write-Output "--- slower than usual (reported only)"; $slower | ForEach-Object { Write-Output $_ } }
try {
  New-Item -ItemType Directory -Force (Split-Path $historyFile) | Out-Null
  $record = [ordered]@{ date = (Get-Date).ToString("s"); c4d = $c4dVersion; c4d_year = $c4dYear; blender = $blenderShort; blender_version = $blenderVersion
                        selection = $runSelection; seconds = [math]::Round($total, 1); passed = $results.Count - $failed.Count - $skipped.Count
                        tests_run = $results.Count - $skipped.Count
                        phases = [ordered]@{}; tests = [ordered]@{} }
  foreach ($phase in $runPhases.Keys) { $record.phases[$phase] = [math]::Round($runPhases[$phase], 1) }
  foreach ($one in $tested) {
    $entry = [ordered]@{ s = [math]::Round($one.Exact, 1); own = (Get-OwnSeconds $one); ok = ($one.Result -eq "passed"); kind = $one.Kind }
    if ($one.Phases) { $entry.phases = @{}; foreach ($key in $one.Phases.Keys) { $entry.phases[$key] = $one.Phases[$key] } }
    $record.tests[$one.Test] = $entry
  }
  Add-Content -Path $historyFile -Value (ConvertTo-Json -InputObject $record -Depth 6 -Compress) -Encoding utf8
  Write-Output "the times of this run are added to $historyFile"
} catch { Write-Output "the time record could not be written: $_" }

Write-Output ("{0} of {1} passed ({2}, {3}){4}" -f ($results.Count - $failed.Count - $skipped.Count), ($results.Count - $skipped.Count), $blenderVersion, $c4dVersion,
  $(if ($skipped.Count) { "; {0} skipped: {1}" -f $skipped.Count, (($skipped | ForEach-Object { $_.Test }) -join ", ") } else { "" }))
Write-Output ("whole run {0:N0} s (build {1:N0} s)" -f $total, $buildSeconds)
if ($failed.Count -gt 0 -or $left -gt 0) { exit 1 }
