// SPDX-License-Identifier: Apache-2.0
#ifndef PREFSCYCLESRENDER_H__
#define PREFSCYCLESRENDER_H__

// Parameter IDs of the plugin's Preferences page. The page stores nothing itself: prefs/settings.cpp
// and prefs/devices.cpp keep the values under keys of their own.
enum
{
	PREF_CYCLES_MAIN_GROUP = 999,
	PREF_CYCLES_BLENDER_PATH = 1000,
	PREF_CYCLES_BLENDER_STATUS = 1001,
	PREF_CYCLES_DETECT = 1002,
	PREF_CYCLES_START_LIMIT = 1016,	// GetBlenderStartLimit (0.5.0)

	// Settings that new render settings start with: prefs/settings.h, GetDefaultEngine.
	PREF_CYCLES_NEW_GROUP = 996,
	PREF_CYCLES_DEFAULT_ENGINE = 1009,
		PREF_CYCLES_DEFAULT_ENGINE_CYCLES = 0,   // the same numbers as CYCLES_ENGINE_CYCLES and _EEVEE (vpcyclesrender.h)
		PREF_CYCLES_DEFAULT_ENGINE_EEVEE = 1,

	// Cycles Render Devices (as in Blender's Preferences > System)
	PREF_CYCLES_DEVICE_GROUP = 998,
	PREF_CYCLES_DEVICE_NOTE = 1006,
	PREF_CYCLES_DEVICE_TYPE = 1003,
		PREF_CYCLES_DEVICE_TYPE_AUTOMATIC = 0,   // the same numbers as prefs/devices.h, DEVICETYPE
		PREF_CYCLES_DEVICE_TYPE_NONE = 1,
		PREF_CYCLES_DEVICE_TYPE_OPTIX = 2,
		PREF_CYCLES_DEVICE_TYPE_CUDA = 3,
		PREF_CYCLES_DEVICE_TYPE_HIP = 4,
		PREF_CYCLES_DEVICE_TYPE_ONEAPI = 5,
		PREF_CYCLES_DEVICE_TYPE_METAL = 6,
	PREF_CYCLES_DEVICES_STATUS = 1004,
	PREF_CYCLES_FIND_DEVICES = 1005,
	// One checkbox per device of the chosen type, made by the page (prefs_page.cpp): 1100 and on.
	PREF_CYCLES_DEVICE_FIRST = 1100,
	PREF_CYCLES_DEVICE_LAST = 1163,

	// The IPR: switches for its riskier features, to turn them off when hunting a fault, and for
	// following changes while they are made (prefs/settings.h).
	PREF_CYCLES_IPR_GROUP = 997,
	PREF_CYCLES_IPR_SKIP_UNCHANGED = 1007,
	PREF_CYCLES_IPR_NAVIGATE = 1008,
	PREF_CYCLES_IPR_LIVE_UPDATES = 1010,	// GetIprLiveUpdates (1009 is the Default Engine)
	PREF_CYCLES_IPR_THREADS_FREE = 1011,	// GetIprThreadsFree
	PREF_CYCLES_IPR_OPTIMIZED_UPDATES = 1012,	// GetIprOptimizedUpdates
	PREF_CYCLES_IPR_MANUAL_REFRESH = 1013,	// GetIprManualRefresh
	PREF_CYCLES_IPR_VIEWPORT = 1014,	// GetIprViewport (0.4.0)

	// Renders to the Picture Viewer (0.5.0).
	PREF_CYCLES_FINAL_GROUP = 995,
	PREF_CYCLES_LIVE_PICTURE_VIEWER = 1015,	// GetLivePictureViewerRender

	// "Import Texture Folders" (0.5.0; 1035 to 1099 have never been used): the user's own words for each map, GetTextureWords.
	// The ids are 1017 plus the map's number in texture_import/map_words.h, TEXTUREMAP; up to 1046 they are kept for further maps.
	PREF_CYCLES_WORDS_GROUP = 994,
	PREF_CYCLES_WORDS_NOTE = 1047,
	PREF_CYCLES_WORDS_COLOR = 1017,
	PREF_CYCLES_WORDS_ROUGHNESS = 1018,
	PREF_CYCLES_WORDS_GLOSS = 1019,
	PREF_CYCLES_WORDS_METALNESS = 1020,
	PREF_CYCLES_WORDS_SPECULAR = 1021,
	PREF_CYCLES_WORDS_NORMAL = 1022,
	PREF_CYCLES_WORDS_BUMP = 1023,
	PREF_CYCLES_WORDS_HEIGHT = 1024,
	PREF_CYCLES_WORDS_OCCLUSION = 1025,
	PREF_CYCLES_WORDS_OPACITY = 1026,
	PREF_CYCLES_WORDS_EMISSION = 1027,
	PREF_CYCLES_WORDS_TRANSMISSION = 1028,
	PREF_CYCLES_WORDS_SUBSURFACE = 1029,
	PREF_CYCLES_WORDS_SHEEN = 1030,
	PREF_CYCLES_WORDS_COAT = 1031,
	PREF_CYCLES_WORDS_COAT_ROUGHNESS = 1032,
	PREF_CYCLES_WORDS_COAT_NORMAL = 1033,
	PREF_CYCLES_WORDS_PACKED = 1034
};

#endif // PREFSCYCLESRENDER_H__
