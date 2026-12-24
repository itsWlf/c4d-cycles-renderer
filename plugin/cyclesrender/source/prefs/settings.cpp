// SPDX-License-Identifier: Apache-2.0
// The plugin's own settings in Cinema 4D's preferences: which Blender to use, and the switches of
// the Preferences page (settings.h).

#include "c4d.h"
#include "maxon/configuration.h"
#include "maxon/spinlock.h"
#include "maxon/atomictypes.h"

#include "vpcyclesrender.h"

#include "../ids.h"
#include "../platform/process_stats.h"
#include "../scene/proxy_export.h"
#include "../session/blender_install.h"
#include "settings.h"

// Tests and render nodes can name the Blender to use without touching the Preferences:
//   g_cyclesRenderBlender=<path to blender.exe>
MAXON_CONFIGURATION_STRING(g_cyclesRenderBlender, "", maxon::CONFIGURATION_CATEGORY::DEVELOPMENT,
	"Cycles Render: path of the Blender executable. Empty: use the one set in the Preferences.");

MAXON_CONFIGURATION_BOOL(g_cyclesRenderIprUnoptimized, false, maxon::CONFIGURATION_CATEGORY::DEVELOPMENT,
	"Cycles Render: the IPR exports without the optimizations of its live updates (every redraw exports the scene, generated meshes are hashed byte by byte, nothing but lights is sent alone), for comparing.");

// The viewport IPR is switched off for users since 0.4.0 (settings.h, IsViewportIprAvailable). Its tests and whoever
// works on it switch it on:
//   g_cyclesRenderViewportIpr=true
MAXON_CONFIGURATION_BOOL(g_cyclesRenderViewportIpr, false, maxon::CONFIGURATION_CATEGORY::DEVELOPMENT,
	"Cycles Render: the viewport IPR (the live render drawn into one of Cinema 4D's views) is available: its command, its menu entries and its switch in the Preferences. Unfinished; off, none of it is there.");

namespace cyclesrender
{

// Keys inside the plugin's container in Cinema 4D's preferences. Never renumber, never reuse.
// (prefs/devices.cpp uses 1010 to 1012, the IPR's test hook 9000 and 9001. 1007 to 1009 and 1013
// to 1019 have never been used; 1027 to 1029 are kept for further switches of the IPR, 1031 to 1039
// for further defaults of new render settings.)
enum
{
	SETTING_BLENDER_PATH = 1000,
	SETTING_BLENDER_STATUS = 1001,
	SETTING_BLENDER_MAJOR = 1002,		///< the version of the Blender at SETTING_BLENDER_PATH, learned when it was stored
	SETTING_BLENDER_MINOR = 1003,
	SETTING_BLENDER_PATCH = 1004,
	SETTING_BLENDER_VERSION_TEXT = 1005,
	SETTING_BLENDER_STAMP = 1006,		///< the executable's date when its version was learned (FileStamp)
	SETTING_IPR_SKIP_UNCHANGED = 1020,
	SETTING_IPR_NAVIGATE = 1021,
	SETTING_IPR_LIVE_UPDATES = 1022,	///< GetIprLiveUpdates()
	SETTING_IPR_THREADS_FREE = 1023,	///< GetIprThreadsFree()
	SETTING_IPR_OPTIMIZED_UPDATES = 1024,	///< GetIprOptimizedUpdates()
	SETTING_IPR_MANUAL_REFRESH = 1025,	///< GetIprManualRefresh()
	SETTING_IPR_VIEWPORT = 1026,	///< GetIprViewport() (0.4.0)
	SETTING_DEFAULT_ENGINE = 1030,		///< GetDefaultEngine()
	SETTING_LIVE_PICTURE_VIEWER = 1040,	///< GetLivePictureViewerRender() (0.5.0)
	SETTING_BLENDER_START_LIMIT = 1041,	///< GetBlenderStartLimit() (0.5.0)
	SETTING_TEXTURE_WORDS_FIRST = 1050	///< GetTextureWords() (0.5.0): this plus the map's number, up to 1079
};

// The container is keyed by the renderer's issued plugin ID so it survives ID changes elsewhere.
static cinema::BaseContainer ReadSettings()
{
	const cinema::BaseContainer* const stored = cinema::GetWorldPluginData(ID_CYCLES_VIDEOPOST);
	return stored ? *stored : cinema::BaseContainer();
}

// When the file at @p path was last written, as text; empty without a file.
static cinema::String FileStamp(const cinema::Filename& path)
{
	return ProxyFileStamp(path);
}

// Whether the version stored with @p path still speaks of the file there: a Blender updated in its place (Steam, a
// portable folder) has another date. Preferences of before the date was stored are believed.
static maxon::Bool IsStoredVersionCurrent(const cinema::BaseContainer& settings, const cinema::Filename& path)
{
	return settings.FindIndex(SETTING_BLENDER_STAMP) == NOTOK || settings.GetString(SETTING_BLENDER_STAMP) == FileStamp(path);
}

// The Blender in use and its version, by path: GetBlenderInUse().
static maxon::Spinlock g_inUseLock;
// cinema::String like the Filename strings it is compared with: with the 2024 SDK (C++17) a
// maxon::String compared with a cinema::String is ambiguous.
static cinema::String g_inUsePath;
static cinema::String g_inUseStamp;
static BlenderInstall g_inUse;
static maxon::Bool g_inUseKnown = false;

static void RememberBlender(const cinema::Filename& path, const BlenderInstall& install)
{
	const cinema::String stamp = FileStamp(path);
	maxon::ScopedLock guard(g_inUseLock);
	g_inUsePath = path.GetString();
	g_inUseStamp = stamp;
	g_inUse = install;
	g_inUseKnown = true;
}

static void StoreBlender(const BlenderInstall& install, const cinema::Filename& path)
{
	cinema::BaseContainer settings = ReadSettings();
	settings.SetFilename(SETTING_BLENDER_PATH, path);
	settings.SetString(SETTING_BLENDER_STATUS, DescribeBlender(install));
	settings.SetInt32(SETTING_BLENDER_MAJOR, install.major);
	settings.SetInt32(SETTING_BLENDER_MINOR, install.minor);
	settings.SetInt32(SETTING_BLENDER_PATCH, install.patch);
	settings.SetString(SETTING_BLENDER_VERSION_TEXT, install.versionText);
	settings.SetString(SETTING_BLENDER_STAMP, FileStamp(path));
	cinema::SetWorldPluginData(ID_CYCLES_VIDEOPOST, settings, false);
	if (install.found)
		RememberBlender(path, install);
}

cinema::Filename GetBlenderPath()
{
	if (!g_cyclesRenderBlender.IsEmpty())
		return cinema::Filename(g_cyclesRenderBlender);
	return ReadSettings().GetFilename(SETTING_BLENDER_PATH);
}

cinema::Filename GetBlenderPathOrDetect()
{
	const cinema::Filename chosen = GetBlenderPath();
	if (chosen.IsPopulated())
		return chosen;

	// Nothing is stored: the look at the first start found none, or has not happened yet. Look
	// again, at most every ten seconds until one is found, and use that one for this session.
	// It is not stored from here: this runs on render threads, and the preferences are written
	// on the main thread only.
	static maxon::Spinlock lock;
	static cinema::Filename detected;
	static maxon::Float64 lookedAt = -1.0e30;
	// Looking runs each Blender it finds (about a second each): who asks meanwhile sleeps until the answer is there, where
	// Lock() would keep a processor core busy.
	while (!lock.AttemptLock())
		cinema::GeSleep(10);
	finally { lock.Unlock(); };
	const maxon::Float64 now = maxon::TimeValue::GetTime().GetSeconds();
	if (!detected.IsPopulated() && now - lookedAt > 10.0)
	{
		lookedAt = now;
		ifnoerr (const BlenderInstall install = DetectBlender())
		{
			if (install.found && install.supported)
				detected = cinema::MaxonConvert(install.executable);
		}
	}
	return detected;
}

BlenderInstall GetBlenderInUse()
{
	const cinema::Filename path = GetBlenderPathOrDetect();
	BlenderInstall install;
	if (!path.IsPopulated())
		return install;
	BlenderInstall kept;
	cinema::String keptStamp;
	maxon::Bool known = false;
	{
		maxon::ScopedLock guard(g_inUseLock);
		if (g_inUseKnown && g_inUsePath == path.GetString())
		{
			kept = g_inUse;
			keptStamp = g_inUseStamp;
			known = true;
		}
	}
	// A Blender that is not supported is never started, so its hello cannot correct the version (NoteBlenderVersion): the
	// file's date says whether another one was put in its place.
	if (known && (kept.supported || keptStamp == FileStamp(path)))
		return kept;

	// The version stored with the path in the preferences (preferences of 0.1 have none) while the file is the same, else
	// ask the executable.
	const cinema::BaseContainer settings = ReadSettings();
	install.executable = cinema::MaxonConvert(path, cinema::MAXONCONVERTMODE::NONE);
	if (g_cyclesRenderBlender.IsEmpty() && settings.GetFilename(SETTING_BLENDER_PATH) == path && settings.GetInt32(SETTING_BLENDER_MAJOR) > 0 &&
		IsStoredVersionCurrent(settings, path))
	{
		install.found = true;
		install.major = settings.GetInt32(SETTING_BLENDER_MAJOR);
		install.minor = settings.GetInt32(SETTING_BLENDER_MINOR);
		install.patch = settings.GetInt32(SETTING_BLENDER_PATCH);
		install.versionText = settings.GetString(SETTING_BLENDER_VERSION_TEXT);
		install.supported = IsSupportedBlender(install.major, install.minor);
	}
	else
	{
		maxon::Result<BlenderInstall> probed = ProbeBlender(install.executable);
		if (probed == maxon::OK)
			install = probed.GetValue();
	}
	// A path without a file is not remembered: the file may be put there later.
	if (install.found)
		RememberBlender(path, install);
	return install;
}

void NoteBlenderVersion(const cinema::Filename& executable, maxon::Int32 major, maxon::Int32 minor, maxon::Int32 patch,
	const maxon::String& versionText)
{
	maxon::ScopedLock guard(g_inUseLock);
	if (!g_inUseKnown || g_inUsePath != executable.GetString())
		return;
	if (g_inUse.major == major && g_inUse.minor == minor && g_inUse.patch == patch)
		return;
	g_inUse.found = true;
	g_inUse.major = major;
	g_inUse.minor = minor;
	g_inUse.patch = patch;
	g_inUse.versionText = versionText;
	g_inUse.supported = IsSupportedBlender(major, minor);
}

maxon::String BlenderPreferencesPlace()
{
	return "Preferences > Renderer > Cycles Render"_s;
}

maxon::String GetBlenderProblem()
{
	const cinema::Filename path = GetBlenderPathOrDetect();
	if (!path.IsPopulated())
	{
		return FormatString("No Blender is selected, and no Blender @ was found where its installer puts it. Choose blender.exe in @.",
			SupportedBlenderVersionsText(), BlenderPreferencesPlace());
	}
	// A path named at start (tests, render nodes) is not the user's choice in the Preferences.
	const maxon::Bool named = !g_cyclesRenderBlender.IsEmpty();
	const maxon::Url executable = cinema::MaxonConvert(path, cinema::MAXONCONVERTMODE::NONE);
	if (executable.IoDetect() != maxon::IODETECT::FILE)
	{
		if (named)
			return FormatString("The Blender named by g_cyclesRenderBlender does not exist: @", path.GetString());
		return FormatString("The Blender selected in @ does not exist: @. Choose blender.exe there again.", BlenderPreferencesPlace(), path.GetString());
	}
	const BlenderInstall install = GetBlenderInUse();
	if (install.found && install.Code() > 0 && !install.supported)
	{
		return FormatString("Blender @ is not supported. Cycles Render needs Blender @: choose one in @.", install.versionText,
			SupportedBlenderVersionsText(), named ? "g_cyclesRenderBlender"_s : BlenderPreferencesPlace());
	}
	return maxon::String();
}

cinema::String GetBlenderStatus()
{
	const cinema::BaseContainer settings = ReadSettings();
	if (settings.FindIndex(SETTING_BLENDER_STATUS) == NOTOK)
		return DescribeBlender(BlenderInstall());
	// The stored line is of the day the path was chosen: the Blender may be gone or another one since.
	const cinema::Filename path = settings.GetFilename(SETTING_BLENDER_PATH);
	if (path.IsPopulated())
	{
		BlenderInstall install;
		install.executable = cinema::MaxonConvert(path, cinema::MAXONCONVERTMODE::NONE);
		if (install.executable.IoDetect() != maxon::IODETECT::FILE)
			return DescribeBlender(install);
		if (g_cyclesRenderBlender.IsEmpty() && !IsStoredVersionCurrent(settings, path))
			return DescribeBlender(GetBlenderInUse());
	}
	return settings.GetString(SETTING_BLENDER_STATUS);
}

void SetBlenderPath(const cinema::Filename& path)
{
	BlenderInstall install;
	if (path.IsPopulated())
	{
		const maxon::Url executable = cinema::MaxonConvert(path, cinema::MAXONCONVERTMODE::NONE);
		maxon::Result<BlenderInstall> probed = ProbeBlender(executable);
		if (probed == maxon::OK)
			install = probed.GetValue();
		else
			install.executable = executable;
	}
	StoreBlender(install, path);
}

cinema::Bool DetectAndStoreBlender()
{
	iferr (const BlenderInstall install = DetectBlender())
		return false;
	if (!install.found || !install.supported)
		return false;
	StoreBlender(install, cinema::MaxonConvert(install.executable));
	return true;
}

cinema::Bool GetIprSkipUnchangedMeshes()
{
	const cinema::BaseContainer* const stored = cinema::GetWorldPluginData(ID_CYCLES_VIDEOPOST);
	return stored ? stored->GetBool(SETTING_IPR_SKIP_UNCHANGED, true) : true;
}

void SetIprSkipUnchangedMeshes(cinema::Bool skip)
{
	cinema::BaseContainer settings = ReadSettings();
	settings.SetBool(SETTING_IPR_SKIP_UNCHANGED, skip);
	cinema::SetWorldPluginData(ID_CYCLES_VIDEOPOST, settings, false);
}

cinema::Bool GetIprNavigate()
{
	const cinema::BaseContainer* const stored = cinema::GetWorldPluginData(ID_CYCLES_VIDEOPOST);
	return stored ? stored->GetBool(SETTING_IPR_NAVIGATE, true) : true;
}

void SetIprNavigate(cinema::Bool navigate)
{
	cinema::BaseContainer settings = ReadSettings();
	settings.SetBool(SETTING_IPR_NAVIGATE, navigate);
	cinema::SetWorldPluginData(ID_CYCLES_VIDEOPOST, settings, false);
}

cinema::Bool GetIprLiveUpdates()
{
	const cinema::BaseContainer* const stored = cinema::GetWorldPluginData(ID_CYCLES_VIDEOPOST);
	return stored ? stored->GetBool(SETTING_IPR_LIVE_UPDATES, true) : true;
}

void SetIprLiveUpdates(cinema::Bool live)
{
	cinema::BaseContainer settings = ReadSettings();
	settings.SetBool(SETTING_IPR_LIVE_UPDATES, live);
	cinema::SetWorldPluginData(ID_CYCLES_VIDEOPOST, settings, false);
}

maxon::Int32 GetBlenderStartLimit()
{
	const cinema::BaseContainer* const stored = cinema::GetWorldPluginData(ID_CYCLES_VIDEOPOST);
	const maxon::Int32 seconds = stored ? stored->GetInt32(SETTING_BLENDER_START_LIMIT, BLENDER_START_LIMIT_DEFAULT) : BLENDER_START_LIMIT_DEFAULT;
	return maxon::ClampValue(seconds, BLENDER_START_LIMIT_MIN, BLENDER_START_LIMIT_MAX);
}

void SetBlenderStartLimit(maxon::Int32 seconds)
{
	cinema::BaseContainer settings = ReadSettings();
	settings.SetInt32(SETTING_BLENDER_START_LIMIT, maxon::ClampValue(seconds, BLENDER_START_LIMIT_MIN, BLENDER_START_LIMIT_MAX));
	cinema::SetWorldPluginData(ID_CYCLES_VIDEOPOST, settings, false);
}

maxon::String BlenderTooSlowText()
{
	return FormatString("Blender did not start in time and was stopped. On a busy computer it can need longer: raise \"Seconds to Wait for Blender to Start\" (now @) in @.",
		GetBlenderStartLimit(), BlenderPreferencesPlace());
}

cinema::Bool GetLivePictureViewerRender()
{
	const cinema::BaseContainer* const stored = cinema::GetWorldPluginData(ID_CYCLES_VIDEOPOST);
	return stored ? stored->GetBool(SETTING_LIVE_PICTURE_VIEWER, true) : true;
}

void SetLivePictureViewerRender(cinema::Bool live)
{
	cinema::BaseContainer settings = ReadSettings();
	settings.SetBool(SETTING_LIVE_PICTURE_VIEWER, live);
	cinema::SetWorldPluginData(ID_CYCLES_VIDEOPOST, settings, false);
}

maxon::Bool IsIprUnoptimized()
{
	return g_cyclesRenderIprUnoptimized;
}

cinema::Bool GetIprOptimizedUpdates()
{
	if (g_cyclesRenderIprUnoptimized)
		return false;
	const cinema::BaseContainer* const stored = cinema::GetWorldPluginData(ID_CYCLES_VIDEOPOST);
	return stored ? stored->GetBool(SETTING_IPR_OPTIMIZED_UPDATES, true) : true;
}

void SetIprOptimizedUpdates(cinema::Bool optimized)
{
	cinema::BaseContainer settings = ReadSettings();
	settings.SetBool(SETTING_IPR_OPTIMIZED_UPDATES, optimized);
	cinema::SetWorldPluginData(ID_CYCLES_VIDEOPOST, settings, false);
}

cinema::Bool GetIprManualRefresh()
{
	if (g_cyclesRenderIprUnoptimized)
		return false;
	const cinema::BaseContainer* const stored = cinema::GetWorldPluginData(ID_CYCLES_VIDEOPOST);
	return stored ? stored->GetBool(SETTING_IPR_MANUAL_REFRESH, false) : false;
}

void SetIprManualRefresh(cinema::Bool manual)
{
	cinema::BaseContainer settings = ReadSettings();
	settings.SetBool(SETTING_IPR_MANUAL_REFRESH, manual);
	cinema::SetWorldPluginData(ID_CYCLES_VIDEOPOST, settings, false);
}

// The switch "Viewport IPR" for the drawing thread, as the main thread last read or wrote it (IsIprViewportAllowed).
static maxon::AtomicBool g_viewportAllowed;

maxon::Bool IsViewportIprAvailable()
{
	return g_cyclesRenderViewportIpr;
}

cinema::Bool GetIprViewport()
{
	const cinema::BaseContainer* const stored = cinema::GetWorldPluginData(ID_CYCLES_VIDEOPOST);
	// Not available: off whatever is stored, so that nothing is ever drawn into a view.
	const cinema::Bool allowed = IsViewportIprAvailable() && (stored ? stored->GetBool(SETTING_IPR_VIEWPORT, true) : true);
	g_viewportAllowed.Set(allowed);
	return allowed;
}

void SetIprViewport(cinema::Bool allowed)
{
	// The drawing stops at once, before anything else learns of it.
	g_viewportAllowed.Set(allowed && IsViewportIprAvailable());
	cinema::BaseContainer settings = ReadSettings();
	settings.SetBool(SETTING_IPR_VIEWPORT, allowed);
	cinema::SetWorldPluginData(ID_CYCLES_VIDEOPOST, settings, false);
}

maxon::Bool IsIprViewportAllowed()
{
	return g_viewportAllowed.LoadRelaxed();
}

maxon::Int32 DefaultIprThreadsFree()
{
	const maxon::Int32 logical = maxon::Int32(platform::GetLogicalProcessorCount());
	return maxon::Max(maxon::Int32(0), maxon::Min(maxon::Max(maxon::Int32(2), logical / 4), logical - 1));
}

maxon::Int32 GetIprThreadsFree()
{
	const cinema::BaseContainer* const stored = cinema::GetWorldPluginData(ID_CYCLES_VIDEOPOST);
	if (!stored || stored->FindIndex(SETTING_IPR_THREADS_FREE) == NOTOK)
		return DefaultIprThreadsFree();
	return maxon::ClampValue(stored->GetInt32(SETTING_IPR_THREADS_FREE), maxon::Int32(0), IPR_THREADS_FREE_MAX);
}

void SetIprThreadsFree(maxon::Int32 threads)
{
	cinema::BaseContainer settings = ReadSettings();
	settings.SetInt32(SETTING_IPR_THREADS_FREE, maxon::ClampValue(threads, maxon::Int32(0), IPR_THREADS_FREE_MAX));
	cinema::SetWorldPluginData(ID_CYCLES_VIDEOPOST, settings, false);
}

maxon::Int32 GetDefaultEngine()
{
	const cinema::BaseContainer* const stored = cinema::GetWorldPluginData(ID_CYCLES_VIDEOPOST);
	const maxon::Int32 engine = stored ? stored->GetInt32(SETTING_DEFAULT_ENGINE, CYCLES_ENGINE_CYCLES) : CYCLES_ENGINE_CYCLES;
	return engine == CYCLES_ENGINE_EEVEE ? CYCLES_ENGINE_EEVEE : CYCLES_ENGINE_CYCLES;
}

void SetDefaultEngine(maxon::Int32 engine)
{
	cinema::BaseContainer settings = ReadSettings();
	settings.SetInt32(SETTING_DEFAULT_ENGINE, engine == CYCLES_ENGINE_EEVEE ? CYCLES_ENGINE_EEVEE : CYCLES_ENGINE_CYCLES);
	cinema::SetWorldPluginData(ID_CYCLES_VIDEOPOST, settings, false);
}

maxon::String GetTextureWords(maxon::Int32 map)
{
	const cinema::BaseContainer* const stored = cinema::GetWorldPluginData(ID_CYCLES_VIDEOPOST);
	return stored ? maxon::String(stored->GetString(SETTING_TEXTURE_WORDS_FIRST + map)) : maxon::String();
}

static maxon::Int32 g_textureWordsVersion = 0;

void SetTextureWords(maxon::Int32 map, const maxon::String& words)
{
	cinema::BaseContainer settings = ReadSettings();
	settings.SetString(SETTING_TEXTURE_WORDS_FIRST + map, words);
	cinema::SetWorldPluginData(ID_CYCLES_VIDEOPOST, settings, false);
	++g_textureWordsVersion;
}

maxon::Int32 GetTextureWordsVersion()
{
	return g_textureWordsVersion;
}

void DetectBlenderOnFirstStart()
{
	if (!g_cyclesRenderBlender.IsEmpty() || ReadSettings().GetFilename(SETTING_BLENDER_PATH).IsPopulated())
		return;
	if (DetectAndStoreBlender())
	{
		ApplicationOutput("Cycles Render: found @ and will use it. Another one can be chosen in @.", GetBlenderPath().GetString(), BlenderPreferencesPlace());
	}
	else
	{
		// Said at every start until one is chosen: nothing renders before.
		ApplicationOutput("Cycles Render: no Blender is selected, and no Blender @ was found where its installer puts it. Choose blender.exe in @.",
			SupportedBlenderVersionsText(), BlenderPreferencesPlace());
	}
}

} // namespace cyclesrender
