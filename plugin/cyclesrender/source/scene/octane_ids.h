// SPDX-License-Identifier: Apache-2.0
// Ids of OctaneRender's own types and parameters: one home for them, as scene/redshift_ids.h is Redshift's.
// Most are what the exporter reads and the converter writes; the others stand beside them so that a group
// reads whole (the MaterialX node types above all). They are Octane's, not this plugin's: never change one.
// No SDK lists them. Each group says where it was found: the plugin ids in Octane's res/c4d_symbols.h, the
// parameter ids in its res/description/<file>.h (an enum, counted as C counts it), read from OctaneRender for
// Cinema 4D 2027.1-2.0.5. "Dumped" is said of what no file holds: the description Octane makes at run time,
// its labels, types and defaults, listed in c4dpy from a new material, shader, tag or object of the kind.
// Only the numbers are kept here, no file of Octane's.

#ifndef CYCLESRENDER_OCTANE_IDS_H__
#define CYCLESRENDER_OCTANE_IDS_H__

#include "c4d.h"

namespace cyclesrender
{

// --- Plugin ids (c4d_symbols.h) -----------------------------------------------------------------------

/// The Octane Material (ID_OCTANE_DIFFUSE_MATERIAL): one plugin for the types Diffuse, Glossy, Specular,
/// Metallic, Toon and Universal (OCT_MATERIAL_TYPE).
static const maxon::Int32 OCTANE_MATERIAL = 1029501;
/// Standard Surface (ID_OCTANE_STANDARD_SURFACE).
static const maxon::Int32 OCTANE_STANDARD_SURFACE = 1058763;
/// The other material plugins: Mix (ID_OCTANE_MIX_MATERIAL), Portal, Composite (ID_OCTANE_COMPOSITE_MATERIAL), Layered,
/// Hair, Clipping, Shadow Catcher, Null, OpenPBR (ID_OCTANE_PBR_MATERIAL: the dump names it "OpenPBR surface material"),
/// Physical Optics, MaterialX Surface. Mix, Composite, Layered, Null and Shadow Catcher are translated in
/// materials/octane_layers.cpp, OpenPBR, Physical Optics and Hair in materials/octane_surfaces.cpp, MaterialX Surface in
/// materials/octane_materialx.cpp; Portal and Clipping are named. Their names in the console come from the plugin (GetTypeName).
static const maxon::Int32 OCTANE_OTHER_MATERIALS[] = { 1029622, 1029623, 1040075, 1052933, 1054119, 1056989, 1057003, 1061767, 1066802,
	1069247, 1069248 };
static const maxon::Int32 OCTANE_MIX_MATERIAL = 1029622, OCTANE_PORTAL_MATERIAL = 1029623, OCTANE_COMPOSITE_MATERIAL = 1040075;
static const maxon::Int32 OCTANE_LAYERED_MATERIAL = 1052933, OCTANE_CLIPPING_MATERIAL = 1056989, OCTANE_SHADOW_CATCHER = 1057003;
static const maxon::Int32 OCTANE_NULL_MATERIAL = 1061767;
/// Hair (ID_OCTANE_HAIR_MATERIAL), OpenPBR (ID_OCTANE_PBR_MATERIAL), Physical Optics and MaterialX Surface (ID_OCTANE_MX_SURFACE):
/// 0.4.0 (materials/octane_surfaces.cpp; MaterialX Surface in materials/octane_materialx.cpp).
static const maxon::Int32 OCTANE_HAIR_MATERIAL = 1054119, OCTANE_OPENPBR_MATERIAL = 1066802, OCTANE_PHYSICAL_OPTICS = 1069247;
static const maxon::Int32 OCTANE_MATERIALX_SURFACE = 1069248;

/// The renderer's video post (ID_OCTANE_VIDEOPOST_RENDERER).
static const maxon::Int32 OCTANE_RENDERER = 1029525;

/// Shaders translated (c4d_symbols.h): RGB Spectrum ("RGB color", ID_OCTANE_RGBSPECTRUM), Float ("Grayscale color",
/// ID_OCTANE_FLOAT_TEXTURE), Image Texture (ID_OCTANE_IMAGE_TEXTURE); read for an Image Texture's placement: Transform
/// (ID_OCTANE_TRANSFORM) and Texture Projection (ID_OCTANE_TEXTURE_PROJECTION).
static const maxon::Int32 OCTANE_RGB_SPECTRUM = 1029504;
static const maxon::Int32 OCTANE_FLOAT_TEXTURE = 1029506;
static const maxon::Int32 OCTANE_IMAGE_TEXTURE = 1029508;
static const maxon::Int32 OCTANE_TRANSFORM = 1030961;
static const maxon::Int32 OCTANE_PROJECTION = 1031460;
/// The Sub Material shader (ID_OCTANE_SUB_MATERIAL), which Composite and Layered materials hold.
static const maxon::Int32 OCTANE_SUB_MATERIAL = 1040369;

/// Every shader plugin of Octane: the 81 that register in Cinema 4D 2027 (dumped), and seven ids of c4d_symbols.h
/// that do not register but may be in old scenes (Saw and Triangle Wave, Null Emission, Math, Normal, Position, Ray
/// direction). A shader whose type is in this list is Octane's; any other in an Octane channel is Cinema 4D's own
/// (or another plugin's) and goes to ShaderTranslator.
static const maxon::Int32 OCTANE_SHADERS[] = {
	1029503, 1029504, 1029505, 1029506, 1029507, 1029508, 1029509, 1029510, 1029511, 1029512, 1029513, 1029514, 1029515, 1029516,
	1029517, 1029518, 1029519, 1029520, 1029521, 1029522, 1029523, 1029640, 1029641, 1029642, 1029975, 1030961, 1031460, 1031605,
	1031901, 1032069, 1033698, 1034143, 1036940, 1036942, 1038090, 1038623, 1038877, 1038878, 1038879, 1038880, 1038882, 1039376,
	1039377, 1039678, 1039681, 1039813, 1040143, 1040369, 1051204, 1052932, 1053013, 1053031, 1054109, 1056125, 1056186, 1056188,
	1056189, 1056190, 1056191, 1056192, 1056193, 1056196, 1056545, 1056908, 1057000, 1057001, 1057002, 1057004, 1057005, 1057006,
	1057007, 1058775, 1058798, 1058853, 1059470, 1059719, 1059770, 1059806, 1060155, 1060156, 1060157, 1060175, 1061972, 1064614,
	1068302, 1072106, 1072107, 1072108 };

// --- The Octane Material (description/OctaneMaterial.h) ---------------------------------------------------

/// OCT_MATERIAL_TYPE and its values OCT_MAT_TYPE_DIFFUSE, _GLOSSY, _SPECULAR, _METAL, _TOON, _UNIVERSAL.
static const maxon::Int32 OCTMAT_TYPE = 2509;
static const maxon::Int32 OCTMAT_TYPE_DIFFUSE = 2510;
static const maxon::Int32 OCTMAT_TYPE_GLOSSY = 2511;
static const maxon::Int32 OCTMAT_TYPE_SPECULAR = 2513;
static const maxon::Int32 OCTMAT_TYPE_METALLIC = 2514;
static const maxon::Int32 OCTMAT_TYPE_TOON = 2515;
static const maxon::Int32 OCTMAT_TYPE_UNIVERSAL = 2516;

/// The channels: colour (a vector), float, texture link, mix (OCT_MATERIAL_<channel>_COLOR, _FLOAT, _LINK, _MIX).
static const maxon::Int32 OCTMAT_DIFFUSE_COLOR = 2515, OCTMAT_DIFFUSE_FLOAT = 2518, OCTMAT_DIFFUSE_LINK = 2517, OCTMAT_DIFFUSE_MIX = 2519;
static const maxon::Int32 OCTMAT_SPECULAR_COLOR = 2522, OCTMAT_SPECULAR_FLOAT = 2523, OCTMAT_SPECULAR_LINK = 2524, OCTMAT_SPECULAR_MIX = 2525;
/// OCT_MAT_REFLECTION_* (hidden in every type's description as dumped; read only to name it).
static const maxon::Int32 OCTMAT_REFLECTION_COLOR = 2526, OCTMAT_REFLECTION_FLOAT = 2527, OCTMAT_REFLECTION_LINK = 2528;
static const maxon::Int32 OCTMAT_ROUGHNESS_COLOR = 2531, OCTMAT_ROUGHNESS_FLOAT = 2532, OCTMAT_ROUGHNESS_LINK = 2533, OCTMAT_ROUGHNESS_MIX = 2534;
/// The film layer: OCT_MATERIAL_FILMWIDTH_LINK, _COLOR, _FLOAT (no mix), OCT_MATERIAL_FILMINDEX.
static const maxon::Int32 OCTMAT_FILMWIDTH_LINK = 2535, OCTMAT_FILMWIDTH_COLOR = 2536, OCTMAT_FILMWIDTH_FLOAT = 2537, OCTMAT_FILMINDEX = 2538;
/// OCT_MATERIAL_BUMP_LINK, OCT_MAT_BUMP_HEIGHT, OCT_MATERIAL_NORMAL_LINK.
static const maxon::Int32 OCTMAT_BUMP_LINK = 2539, OCTMAT_BUMP_HEIGHT = 2643, OCTMAT_NORMAL_LINK = 2542;
static const maxon::Int32 OCTMAT_OPACITY_LINK = 2545, OCTMAT_OPACITY_COLOR = 2546, OCTMAT_OPACITY_FLOAT = 2547, OCTMAT_OPACITY_MIX = 2548;
/// OCT_MATERIAL_INDEX (the dielectric IOR), OCT_MATERIAL_DISPCOEFF_B, OCT_MAT_1_DIV_IOR_LINK, OCT_MATERIAL_INDEX_LINK.
static const maxon::Int32 OCTMAT_INDEX = 2551, OCTMAT_DISPERSION = 2552, OCTMAT_INVERSE_IOR_LINK = 2619, OCTMAT_INDEX_LINK = 2649;
/// OCT_MATERIAL_TRANSMISSION_COLOR, _LINK, _FLOAT (no mix), UNIVMAT_TRANSMISSION_TYPE (0 specular, 1 diffuse, 2 thin wall,
/// 3 thin wall diffuse).
static const maxon::Int32 OCTMAT_TRANSMISSION_COLOR = 2554, OCTMAT_TRANSMISSION_LINK = 2555, OCTMAT_TRANSMISSION_FLOAT = 2556;
static const maxon::Int32 OCTMAT_TRANSMISSION_TYPE = 2632;
/// Links named when used: OCT_MATERIAL_EMISSION, _MEDIUM, _DISPLACEMENT_LINK, _ROUNDEDGE_LINK, OCT_MAT_MATERIAL_LAYER.
static const maxon::Int32 OCTMAT_EMISSION = 2557, OCTMAT_MEDIUM = 2560, OCTMAT_DISPLACEMENT = 2580, OCTMAT_ROUNDEDGE = 2582, OCTMAT_MATERIAL_LAYER = 2630;
/// Switches of the Common group: OCT_MATERIAL_MATTE (shadow catcher), _SMOOTH, _FAKESHADOW, _AFFECT_ALPHA, _THIN_WALL,
/// _PRIORITY, OCT_MAT_ROUNDED_EDGES_RADIUS.
static const maxon::Int32 OCTMAT_MATTE = 2558, OCTMAT_SMOOTH = 2559, OCTMAT_FAKESHADOW = 2562, OCTMAT_AFFECT_ALPHA = 2583, OCTMAT_THIN_WALL = 2628;
static const maxon::Int32 OCTMAT_PRIORITY = 2633;
/// The "use" switches (OCT_MAT_USE_*): what a switched-off channel does was measured for the diffuse, specular and opacity
/// switches (off: as if the channel were black, black, opaque) and for the specular map's (no effect).
static const maxon::Int32 OCTMAT_USE_DIFFUSE = 2563, OCTMAT_USE_SPECULAR = 2564, OCTMAT_USE_ROUGHNESS = 2565, OCTMAT_USE_FILM = 2567;
static const maxon::Int32 OCTMAT_USE_BUMP = 2569, OCTMAT_USE_NORMAL = 2570, OCTMAT_USE_OPACITY = 2571, OCTMAT_USE_TRANSMISSION = 2574;
static const maxon::Int32 OCTMAT_USE_EMISSION = 2575, OCTMAT_USE_MEDIUM = 2576, OCTMAT_USE_DISPLACEMENT = 2578, OCTMAT_USE_ANISOTROPY = 2597;
static const maxon::Int32 OCTMAT_USE_SHEEN = 2604, OCTMAT_USE_COATING = 2614, OCTMAT_USE_MATERIAL_LAYER = 2629, OCTMAT_USE_ROUNDEDGES = 2631;
/// OCT_MAT_BRDF_MODEL (the specular lobe: 0 Octane, 1 Beckmann, 2 GGX, 3 Ward) and OCT_MAT_DIFFUSE_BRDF_MODEL (0 Octane,
/// 1 Lambertian, 2 Oren-Nayar, 3 Oren-Nayar energy preserving, 4 Burley; the dump's labels).
static const maxon::Int32 OCTMAT_BRDF_MODEL = 2585, OCTMAT_DIFFUSE_BRDF_MODEL = 2645;
/// The metallic channel ("Specular map" in the symbols): OCT_MAT_SPECULAR_MAP_FLOAT, _LINK; OCT_MAT_METALLIC_MODE
/// (0 Artistic, 1 IOR + color, 2 RGB IOR) and OCT_MAT_METALLIC_EDGETINT.
static const maxon::Int32 OCTMAT_METALLIC_FLOAT = 2613, OCTMAT_METALLIC_LINK = 2587, OCTMAT_METALLIC_MODE = 2606, OCTMAT_EDGE_TINT = 2639;
/// OCT_MAT_ANISOTROPY_FLOAT (-1..1), OCT_MAT_ANISOTROPY_LINK, OCT_MAT_ANISOTROPY_ROTATION_LINK.
static const maxon::Int32 OCTMAT_ANISOTROPY = 2590, OCTMAT_ANISOTROPY_LINK = 2647, OCTMAT_ANISOTROPY_ROTATION_LINK = 2591;
/// The sheen layer: OCT_MAT_SHEEN_MAP_FLOAT, OCT_MAT_SHEEN_LINK, OCT_MAT_SHEEN_ROUGH_FLOAT, _ROUGHNESS_LINK, _BUMP_LINK, _NORMAL_LINK.
static const maxon::Int32 OCTMAT_SHEEN_FLOAT = 2624, OCTMAT_SHEEN_LINK = 2605, OCTMAT_SHEEN_ROUGHNESS = 2611, OCTMAT_SHEEN_ROUGHNESS_LINK = 2625;
static const maxon::Int32 OCTMAT_SHEEN_BUMP_LINK = 2626, OCTMAT_SHEEN_NORMAL_LINK = 2627;
/// The coating layer: OCT_MAT_COATING_MAP_FLOAT, OCT_MAT_COATING_LINK, _ROUGHNESS_FLOAT, _ROUGHNESS_LINK, _INDEX, _INDEX_LINK,
/// _BUMP_LINK, _NORMAL_LINK.
static const maxon::Int32 OCTMAT_COATING_FLOAT = 2620, OCTMAT_COATING_LINK = 2615, OCTMAT_COATING_ROUGHNESS = 2616, OCTMAT_COATING_ROUGHNESS_LINK = 2621;
static const maxon::Int32 OCTMAT_COATING_INDEX = 2617, OCTMAT_COATING_INDEX_LINK = 2650, OCTMAT_COATING_BUMP_LINK = 2622, OCTMAT_COATING_NORMAL_LINK = 2623;
/// The Toon type's ramps (OCT_MAT_TOON_DIFFUSE_RAMP), only to name.
static const maxon::Int32 OCTMAT_TOON_DIFFUSE_RAMP = 2593;

// --- The Sub Material shader (description/OctaneSubMaterial.h) --------------------------------------------------
/// SUBMAT_MAT1_TYPE (1 Diffuse, 2 Glossy, 4 Specular, 8 Metallic, 16 Toon, 32 Universal, 64 Standard Surface) and the
/// channels of its Octane Material part, a value and a link each (SUBMAT_MAT1_<channel>_VALUE, _LINK): no float, no mix.
/// Its Standard Surface part has the ids of Standard Surface itself (SUBMAT_STD_*). Composite and Layered materials hold
/// Sub Materials (0.4.0); the colour channels hold a vector, the others a number.
static const maxon::Int32 SUBMAT_TYPE = 1400;
static const maxon::Int32 SUBMAT_DIFFUSE_VALUE = 1437, SUBMAT_DIFFUSE_LINK = 1406, SUBMAT_SPECULAR_VALUE = 1438, SUBMAT_SPECULAR_LINK = 1407;
static const maxon::Int32 SUBMAT_ROUGHNESS_VALUE = 1439, SUBMAT_ROUGHNESS_LINK = 1408, SUBMAT_METALLIC_VALUE = 1441, SUBMAT_METALLIC_LINK = 1410;
static const maxon::Int32 SUBMAT_OPACITY_VALUE = 1443, SUBMAT_OPACITY_LINK = 1413, SUBMAT_TRANSMISSION_VALUE = 1444, SUBMAT_TRANSMISSION_LINK = 1415;
static const maxon::Int32 SUBMAT_SHEEN_VALUE = 1445, SUBMAT_SHEEN_LINK = 1419, SUBMAT_SHEEN_ROUGHNESS = 1458, SUBMAT_SHEEN_ROUGHNESS_LINK = 1423;
static const maxon::Int32 SUBMAT_COATING_VALUE = 1448, SUBMAT_COATING_LINK = 1422, SUBMAT_COATING_ROUGHNESS = 1464, SUBMAT_COATING_ROUGHNESS_LINK = 1424;
static const maxon::Int32 SUBMAT_COATING_INDEX = 1465, SUBMAT_FILMWIDTH_VALUE = 1449, SUBMAT_FILMWIDTH_LINK = 1416, SUBMAT_FILMINDEX = 1429;
static const maxon::Int32 SUBMAT_INDEX = 1426, SUBMAT_ANISOTROPY = 1430, SUBMAT_ANISOTROPY_ROTATION_LINK = 1417, SUBMAT_BUMP_LINK = 1414;
static const maxon::Int32 SUBMAT_BUMP_HEIGHT = 1516, SUBMAT_NORMAL_LINK = 1418, SUBMAT_EMISSION_LINK = 1411, SUBMAT_MEDIUM_LINK = 1412;
static const maxon::Int32 SUBMAT_DISPLACEMENT_LINK = 1425, SUBMAT_ROUNDEDGE_LINK = 1502, SUBMAT_MATERIAL_LAYER = 1504, SUBMAT_TRANSMISSION_TYPE = 1506;
static const maxon::Int32 SUBMAT_BRDF_MODEL = 1405, SUBMAT_DIFFUSE_BRDF_MODEL = 1374, SUBMAT_METALLIC_MODE = 1457;
/// Its other links and settings, as the Octane Material's: the anisotropy's link, the sheen's and the coating's own bump and normal maps, the
/// links of the coating's IOR, of the IOR and of 1/IOR, the reflection, the dispersion, and the switches of the Common group.
static const maxon::Int32 SUBMAT_ANISOTROPY_LINK = 1518, SUBMAT_SHEEN_BUMP_LINK = 1467, SUBMAT_SHEEN_NORMAL_LINK = 1468;
static const maxon::Int32 SUBMAT_COATING_BUMP_LINK = 1469, SUBMAT_COATING_NORMAL_LINK = 1470, SUBMAT_COATING_INDEX_LINK = 1521, SUBMAT_INDEX_LINK = 1520;
static const maxon::Int32 SUBMAT_INVERSE_IOR_LINK = 1466, SUBMAT_REFLECTION_LINK = 1409, SUBMAT_DISPERSION = 1432;
static const maxon::Int32 SUBMAT_MATTE = 1435, SUBMAT_SMOOTH = 1433, SUBMAT_FAKESHADOW = 1431, SUBMAT_AFFECT_ALPHA = 1434, SUBMAT_THIN_WALL = 1503;
static const maxon::Int32 SUBMAT_PRIORITY = 1507;
/// The "use" switches of its channels (SUBMAT_USE_*).
static const maxon::Int32 SUBMAT_USE_DIFFUSE = 1471, SUBMAT_USE_SPECULAR = 1472, SUBMAT_USE_ROUGHNESS = 1474, SUBMAT_USE_ANISOTROPY = 1477;
static const maxon::Int32 SUBMAT_USE_SHEEN = 1478, SUBMAT_USE_COATING = 1479, SUBMAT_USE_FILM = 1480, SUBMAT_USE_BUMP = 1481, SUBMAT_USE_NORMAL = 1482;
static const maxon::Int32 SUBMAT_USE_OPACITY = 1483, SUBMAT_USE_TRANSMISSION = 1484, SUBMAT_USE_EMISSION = 1486, SUBMAT_USE_MEDIUM = 1487;
static const maxon::Int32 SUBMAT_USE_ROUNDEDGES = 1491;
/// The Sub Material's "Material layer" switch (its tab, SUBMAT_USE_MATERIAL_LAYER: off by default, and off the layer counts not,
/// measured on the Octane Material's own switch).
static const maxon::Int32 SUBMAT_USE_MATERIAL_LAYER = 1489;

// --- The Mix, Composite and Layered materials and their parts (0.4.0) ------------------------------------------------
// Types and defaults dumped from c4dpy; what each does measured (docs/reference/c4d-sdk.md,
// "Octane").

/// Mix material (OctaneMixMaterial.h): MIXMATERIAL_AMOUNT_FLOAT (0.5) and _AMOUNT_LNK, the two materials (MIXMATERIAL_TEXTURE1,
/// _TEXTURE2: links to materials), OCT_MIXMATERIAL_DISPLACEMENT_LINK.
static const maxon::Int32 MIXMAT_AMOUNT = 1277, MIXMAT_AMOUNT_LINK = 1270, MIXMAT_MATERIAL1 = 1271, MIXMAT_MATERIAL2 = 1272, MIXMAT_DISPLACEMENT = 1276;
/// Composite material (OctaneBlendMaterial.h): BLENDMAT_NUM_OF_MATERIALS (1..12), per slot n from 0: BLENDMAT_MAT<n+1>_LINK
/// (1300 + n), _AMOUNT_LNK (1340 + 2 n) and _AMOUNT_FLOAT (1341 + 2 n: the mask), _ENABLE (1700 + n); BLENDMAT_DISPLACEMENT_LINK.
static const maxon::Int32 COMPOSITE_COUNT = 1200, COMPOSITE_SLOT = 1300, COMPOSITE_MASK_LINK = 1340, COMPOSITE_MASK = 1341, COMPOSITE_ENABLE = 1700;
static const maxon::Int32 COMPOSITE_DISPLACEMENT = 1204, COMPOSITE_SLOTS = 12;
/// Layered material (OctaneLayeredMaterial.h): LAYEREDMAT_NUM_OF_LAYERS (1..12, the base counted), the base LAYEREDMAT_MAT1_LINK and
/// the layers LAYEREDMAT_MAT2..12_LINK, LAYEREDMAT_DISPLACEMENT_LINK.
static const maxon::Int32 LAYERED_COUNT = 1200, LAYERED_BASE = 1300, LAYERED_DISPLACEMENT = 1204, LAYERED_SLOTS = 12;
/// Material Layer shader (ID_OCTANE_MATERIAL_LAYER, MaterialLayer.h; its description is made at run time per type and was dumped):
/// MATLAYER_LAYER_TYPE (1 diffuse, 2 layer group, 4 metallic, 8 sheen, 16 specular, 32 an unnamed coating), _ENABLED, _BRDF_MODEL
/// (the diffuse layer's as the diffuse models, the others' as the specular ones), the group's layers MATLAYER_LAYER1..8_LINK (2050...).
/// Its channels have the Sub Material's ids (a value and a link): diffuse 1437/1406, specular 1438/1407, roughness 1439/1408,
/// sheen 1445/1419 and its roughness 1458/1423, IOR 1426 (link 1520), anisotropy 1430 (1518) and rotation 1442 (1417), film width
/// 1449 (1416) and IOR 1429, bump 1414 with its height 1516, normal 1418, opacity 1443/1413, transmission 1415, thin layer 1505,
/// metallic mode 1457, dispersion 1432; the layer weight 2902 (measured: changes nothing) and the sheen's BRDF 2664 (10 sheen, 19 fuzz).
static const maxon::Int32 OCTANE_MATERIAL_LAYER = 1052932, LAYER_TYPE = 1191, LAYER_ENABLED = 1194, LAYER_BRDF = 2002, LAYER_GROUP_FIRST = 2050;
static const maxon::Int32 LAYER_TYPE_DIFFUSE = 1, LAYER_TYPE_GROUP = 2, LAYER_TYPE_METALLIC = 4, LAYER_TYPE_SHEEN = 8, LAYER_TYPE_SPECULAR = 16;
static const maxon::Int32 LAYER_DIFFUSE = 1437, LAYER_DIFFUSE_LINK = 1406, LAYER_SPECULAR = 1438, LAYER_SPECULAR_LINK = 1407;
static const maxon::Int32 LAYER_ROUGHNESS = 1439, LAYER_ROUGHNESS_LINK = 1408, LAYER_SHEEN = 1445, LAYER_SHEEN_LINK = 1419;
static const maxon::Int32 LAYER_SHEEN_ROUGHNESS = 1458, LAYER_SHEEN_ROUGHNESS_LINK = 1423, LAYER_SHEEN_BRDF = 2664, LAYER_IOR = 1426, LAYER_IOR_LINK = 1520;
static const maxon::Int32 LAYER_ANISOTROPY = 1430, LAYER_ANISOTROPY_LINK = 1518, LAYER_ROTATION_LINK = 1417, LAYER_FILM = 1449, LAYER_FILM_LINK = 1416;
static const maxon::Int32 LAYER_FILM_IOR = 1429, LAYER_BUMP_LINK = 1414, LAYER_BUMP_HEIGHT = 1516, LAYER_NORMAL_LINK = 1418, LAYER_OPACITY = 1443;
static const maxon::Int32 LAYER_OPACITY_LINK = 1413, LAYER_TRANSMISSION_LINK = 1415, LAYER_THIN = 1505, LAYER_METALLIC_MODE = 1457, LAYER_DISPERSION = 1432;
static const maxon::Int32 LAYER_RETRO_REFLECTIVE = 2900;
/// Material Link (ID_OCTANE_MATERIAL_LINK, MaterialLink.h: MATERIAL_LINK): a shader that stands for the material it links.
static const maxon::Int32 OCTANE_MATERIAL_LINK = 1068302, MATERIAL_LINK_LINK = 1140;
/// Null material (octaneNullMaterial.h): enabled, medium, opacity and its link, affect alpha, displacement, round edges, emission.
static const maxon::Int32 NULLMAT_MEDIUM = 1097, NULLMAT_AFFECT_ALPHA = 1100, NULLMAT_DISPLACEMENT = 1101, NULLMAT_ROUNDEDGE = 1104, NULLMAT_EMISSION = 2001;
/// Shadow Catcher material (ShadowCatcherMaterial.h): enabled, opacity.
static const maxon::Int32 SHADOWCATCHER_ENABLED = 1200, SHADOWCATCHER_OPACITY = 1201;

// --- Octane's "dynamic" nodes (description/OctaneNode.h; 0.4.0) ----------------------------------------------------------
// OpenPBR, Physical Optics and MaterialX Surface have no parameters of their own in their description files: the node type is in
// OCTANE_NODE_TYPE (1000, Octane's raw NodeType), each input's value in the sub-container OCTANE_NODE_PIN_VALUES (1001) and what is
// linked into it (a BaseLink to a shader inserted into the material) in OCTANE_NODE_PIN_LINKS (1002), both keyed by the pin's id
// (OCTANE_P_*: Octane's pin id plus OCTANE_NODE_IDS_START, 10000). Their run-time descriptions name each as the DescID (1001, pin);
// the containers' entries and defaults were read in c4dpy. The generic Octane Shader
// (ID_OCTANE_SHADER, 1064614) is any Octane node by its type: a MaterialX BSDF (NT_MAT_MX_*, 50145 to 50161) or texture (NT_TEX_MX_*).
static const maxon::Int32 OCTANE_NODE_TYPE = 1000, OCTANE_NODE_PIN_VALUES = 1001, OCTANE_NODE_PIN_LINKS = 1002;

/// OpenPBR's pins (OCTANE_P_*, in its description's groups): base weight, colour (0.8), diffuse roughness, its model ("Diffuse BRDF
/// model": 0 Octane, 1 Lambertian, 2 Oren-Nayar, 3 Oren-Nayar energy preserving, the default, 4 Burley), metalness; specular weight,
/// colour, roughness (0.3), haze and its spread, IOR (1.5), anisotropy, retro-reflectivity; transmission weight, colour, depth,
/// scatter and its anisotropy, dispersion scale and Abbe number, dielectric priority; subsurface weight, colour (0.8), radius (1) and
/// its scale (a colour, (1, 0.5, 0.25)), anisotropy; the medium; coat weight, colour, roughness, IOR (1.6), anisotropy, darkening (1),
/// bump, normal, tangent; fuzz weight, colour, roughness (0.5); emission weight, luminance, colour, the emission link; thin film weight,
/// thickness (micrometres, 0.5), IOR (1.4); thin wall, bump, bump height (0.001), normal, tangent, displacement, smooth, smooth shadow
/// terminator, round edges, opacity, fake shadows, affect alpha, allow caustics, material layer.
static const maxon::Int32 PBR_BASE_WEIGHT = 10762, PBR_BASE_COLOR = 10763, PBR_DIFFUSE_ROUGHNESS = 10768, PBR_DIFFUSE_MODEL = 10888;
static const maxon::Int32 PBR_METALNESS = 10410, PBR_SPECULAR_WEIGHT = 10222, PBR_SPECULAR_COLOR = 10772, PBR_SPECULAR_ROUGHNESS = 10204;
static const maxon::Int32 PBR_SPECULAR_HAZE = 12761, PBR_SPECULAR_IOR = 10951, PBR_SPECULAR_ANISOTROPY = 10764, PBR_RETRO_REFLECTIVITY = 12743;
static const maxon::Int32 PBR_TRANSMISSION_WEIGHT = 10245, PBR_TRANSMISSION_COLOR = 10776, PBR_TRANSMISSION_DEPTH = 10777, PBR_SCATTER = 10211;
static const maxon::Int32 PBR_DISPERSION_SCALE = 12698, PBR_DISPERSION_ABBE = 10033, PBR_PRIORITY = 10564, PBR_FAKE_SHADOWS = 10046;
static const maxon::Int32 PBR_AFFECT_ALPHA = 10146, PBR_SUBSURFACE_WEIGHT = 10773, PBR_SUBSURFACE_COLOR = 10775, PBR_SUBSURFACE_RADIUS = 10142;
static const maxon::Int32 PBR_SUBSURFACE_SCALE = 10209, PBR_SUBSURFACE_ANISOTROPY = 10774, PBR_MEDIUM = 10110, PBR_COAT_WEIGHT = 10437;
static const maxon::Int32 PBR_COAT_COLOR = 12704, PBR_COAT_ROUGHNESS = 10438, PBR_COAT_IOR = 10952, PBR_COAT_ANISOTROPY = 10765;
static const maxon::Int32 PBR_COAT_DARKENING = 12699, PBR_COAT_BUMP = 10477, PBR_COAT_NORMAL = 10478, PBR_COAT_TANGENT = 12703;
static const maxon::Int32 PBR_FUZZ_WEIGHT = 12700, PBR_FUZZ_COLOR = 12701, PBR_FUZZ_ROUGHNESS = 12702, PBR_EMISSION_WEIGHT = 10751;
static const maxon::Int32 PBR_EMISSION_LUMINANCE = 12705, PBR_EMISSION_COLOR = 10748, PBR_EMISSION = 10041, PBR_FILM_WEIGHT = 12697;
static const maxon::Int32 PBR_FILM_THICKNESS = 10049, PBR_FILM_IOR = 10953, PBR_THIN_WALL = 10482, PBR_BUMP = 10018, PBR_BUMP_HEIGHT = 10959;
static const maxon::Int32 PBR_NORMAL = 10119, PBR_TANGENT = 12598, PBR_DISPLACEMENT = 10034, PBR_SMOOTH = 10218, PBR_ROUND_EDGES = 10467;
static const maxon::Int32 PBR_OPACITY = 10125, PBR_MATERIAL_LAYER = 10474;

/// Physical Optics' pins (the same OCTANE_P_* ids where OpenPBR has the input): albedo (a colour, 0.7), transmission (a colour, black),
/// opacity, metallic, metallic edge tint, the medium; roughness (0.1), retro-reflective (a switch), light coherence (micrometres), the grating's
/// weight, height (micrometres), profile, lobe count, pitch X and Y (micrometres), rotation; the IOR (1.5), dispersion coefficient and mode, the
/// extraordinary IOR delta and its dispersion, the optical axis; film thickness (micrometres), IOR (1.45), extraordinary delta, optical axis,
/// polarizer intensity and angle; thin wall, bump, normal, displacement, priority, smooth, round edges, material layer, allow
/// caustics, fake shadows.
static const maxon::Int32 PO_ALBEDO = 10409, PO_TRANSMISSION = 10245, PO_OPACITY = 10125, PO_METALLIC = 10410, PO_EDGE_TINT = 10732;
static const maxon::Int32 PO_MEDIUM = 10110, PO_ROUGHNESS = 10204, PO_RETRO_REFLECTIVE = 12743, PO_COHERENCE = 12758, PO_GRATING_WEIGHT = 12750;
static const maxon::Int32 PO_GRATING_HEIGHT = 12744, PO_IOR = 10080, PO_DISPERSION = 10033, PO_BIREFRINGENCE = 12753, PO_FILM_THICKNESS = 10049;
static const maxon::Int32 PO_FILM_IOR = 10953, PO_FILM_BIREFRINGENCE = 12756, PO_POLARIZER = 12757, PO_THIN_WALL = 10482, PO_BUMP = 10018;
static const maxon::Int32 PO_BUMP_HEIGHT = 10959, PO_NORMAL = 10119, PO_DISPLACEMENT = 10034, PO_PRIORITY = 10564, PO_SMOOTH = 10218;
static const maxon::Int32 PO_ROUND_EDGES = 10467, PO_MATERIAL_LAYER = 10474;

/// MaterialX Surface's BSDF (OCTANE_P_BSDF, a link to a MaterialX BSDF node) and EDF (a colour); the rest below, "MaterialX".
static const maxon::Int32 MX_BSDF = 12738, MX_EDF = 12739;

// --- MaterialX (0.4.0): the MaterialX Surface material and its nodes -------------------------------------------------------
// Read from the installed res/description/OctaneNode.h (OCTANE_NT_MAT_MX_*, OCTANE_NT_TEX_MX_*, OCTANE_P_*) and measured
// in c4dpy (every node type made as a generic Octane Shader, its containers and run-time description dumped).
// What each node becomes: docs/reference/c4d-sdk.md, "Octane", "MaterialX Surface".

/// The generic Octane Shader (ID_OCTANE_SHADER): any Octane node by its type in OCTANE_NODE_TYPE; here a MaterialX BSDF or texture.
static const maxon::Int32 OCTANE_GENERIC_SHADER = 1064614;
/// A dynamic node's attributes (the sub-container 1003): the input type of a MaterialX texture node (OCTANE_MX_TYPE_*), "toggle
/// secondary input type" (the second input is a float: colour x float) and the output type where the node offers a choice.
static const maxon::Int32 OCTANE_NODE_ATTRIBUTES = 1003, OCTANE_ATTRIBUTE_OUTPUT_TYPE = 10498, OCTANE_ATTRIBUTE_TOGGLE = 10499;
static const maxon::Int32 OCTANE_ATTRIBUTE_INPUT_TYPE = 10500;
static const maxon::Int32 OCTANE_MX_TYPE_FLOAT = 2, OCTANE_MX_TYPE_VECTOR2 = 4, OCTANE_MX_TYPE_VECTOR3 = 8, OCTANE_MX_TYPE_VECTOR4 = 16;
static const maxon::Int32 OCTANE_MX_TYPE_COLOR4 = 32, OCTANE_MX_TYPE_COLOR3 = 64;
// (A MaterialX texture pin's value is a Vector4d, for which the C++ SDK has the ids DTYPE_VECTOR4D and VECTOR4D_X to _W but no class:
// octane_pins.h reads its four numbers.)
/// The colour space of a MaterialX constant or image: a sub-container in the pin MXP_COLORSPACE holding the space as the Image
/// Texture's IMAGETEX_SPACE_* (406) and an OCIO name (407).
static const maxon::Int32 OCTANE_SPACE_ID = 406, OCTANE_SPACE_OCIO = 407;

/// The MaterialX Surface material's own pins (node type 50144): the BSDF graph, the EDF (a colour, linkable), an emission shader
/// (renders nothing), opacity, displacement, round edges, and the switches named when off their defaults.
static const maxon::Int32 MX_SURFACE_EMISSION = 10041, MX_SURFACE_OPACITY = 10125, MX_SURFACE_DISPLACEMENT = 10034, MX_SURFACE_ROUND_EDGES = 10467;
static const maxon::Int32 MX_SURFACE_THIN_WALL = 10482, MX_SURFACE_FAKE_SHADOWS = 10046, MX_SURFACE_SMOOTH = 10218, MX_SURFACE_PRIORITY = 10564;

/// The MaterialX BSDF nodes (OCTANE_NT_MAT_MX_*) and the two media (VDF) nodes.
static const maxon::Int32 MXB_LAYER = 50145, MXB_MIX = 50146, MXB_ADD = 50147, MXB_MULTIPLY = 50148, MXB_TRANSLUCENT = 50149, MXB_SUBSURFACE = 50150;
static const maxon::Int32 MXB_ABSORPTION_VDF = 50151, MXB_ANISOTROPIC_VDF = 50152, MXB_OREN_NAYAR = 50153, MXB_SHEEN = 50154, MXB_BURLEY = 50155;
static const maxon::Int32 MXB_SCHLICK = 50156, MXB_DIELECTRIC = 50160, MXB_CONDUCTOR = 50161;
/// Their pins: every lobe's layer weight, enabled, bump with its height and normal; layer's top and base; mix's fg, bg and mix; add's
/// and multiply's in1 and in2; colour, roughness (a float on the diffuses and the sheen, a vector (alpha x, alpha y, 0) on the
/// reflecting lobes), energy compensation, radius, anisotropy, the sheen's mode (a string: "conty_kulla", "zeltner"); the Schlick's
/// Color0, Color82, Color90 and exponent; the scatter mode (a string: "R", "T", "RT"), tint, IOR (a float on the dielectric, a vector
/// on the conductor), extinction, thin film thickness (nm) and IOR, tangent, retro-reflective.
static const maxon::Int32 MXB_P_WEIGHT = 12741, MXB_P_ENABLED = 10042, MXB_P_BUMP = 10018, MXB_P_BUMP_HEIGHT = 10959, MXB_P_NORMAL = 10119;
static const maxon::Int32 MXB_P_TOP = 12740, MXB_P_BASE = 10762, MXB_P_FG = 12604, MXB_P_BG = 12630, MXB_P_MIX = 12624, MXB_P_IN1 = 10527, MXB_P_IN2 = 10528;
static const maxon::Int32 MXB_P_COLOR = 12732, MXB_P_ROUGHNESS = 10204, MXB_P_ENERGY_COMPENSATION = 12763, MXB_P_RADIUS = 10142, MXB_P_ANISOTROPY = 10358;
static const maxon::Int32 MXB_P_SHEEN_MODE = 10324, MXB_P_COLOR0 = 12733, MXB_P_COLOR82 = 12769, MXB_P_COLOR90 = 12734, MXB_P_EXPONENT = 12737;
static const maxon::Int32 MXB_P_SCATTER_MODE = 12770, MXB_P_TINT = 10853, MXB_P_IOR = 10951, MXB_P_EXTINCTION = 12771, MXB_P_FILM_THICKNESS = 10049;
static const maxon::Int32 MXB_P_FILM_IOR = 10953, MXB_P_TANGENT = 12598, MXB_P_RETRO_REFLECTIVE = 12743;

/// The MaterialX texture nodes (OCTANE_NT_TEX_MX_*), all 145: 92 translated (materials/octane_materialx_nodes.cpp), 53 named.
static const maxon::Int32 MXT_IMAGE = 50001, MXT_TILEDIMAGE = 50002, MXT_CONSTANT = 50003, MXT_RAMPLR = 50004, MXT_RAMPTB = 50005, MXT_RAMP4 = 50006;
static const maxon::Int32 MXT_SPLITLR = 50007, MXT_SPLITTB = 50008, MXT_NOISE2D = 50009, MXT_NOISE3D = 50010, MXT_FRACTAL3D = 50011;
static const maxon::Int32 MXT_CELLNOISE2D = 50012, MXT_CELLNOISE3D = 50013, MXT_WORLEYNOISE2D = 50014, MXT_WORLEYNOISE3D = 50015;
static const maxon::Int32 MXT_POSITION = 50016, MXT_NORMAL = 50017, MXT_TANGENT = 50018, MXT_BITANGENT = 50019, MXT_TEXCOORD = 50020;
static const maxon::Int32 MXT_FRAME = 50021, MXT_TIME = 50022, MXT_UPDIRECTION = 50023, MXT_ADD = 50024, MXT_SUBTRACT = 50026;
static const maxon::Int32 MXT_TRANSFORMMATRIX3X3 = 50027, MXT_DIVIDE = 50028, MXT_COMBINE2_VECTOR2FLOAT = 50029, MXT_MULTIPLY = 50030;
static const maxon::Int32 MXT_COMBINE2_VECTOR3FLOAT = 50031, MXT_MODULO = 50032, MXT_ABSVAL = 50033, MXT_SIGN = 50034, MXT_FLOOR = 50035;
static const maxon::Int32 MXT_CEIL = 50036, MXT_ROUND = 50037, MXT_POWER = 50038, MXT_SIN = 50039, MXT_COS = 50040, MXT_TAN = 50041;
static const maxon::Int32 MXT_ASIN = 50042, MXT_ACOS = 50043, MXT_ATAN2 = 50044, MXT_SQRT = 50045, MXT_LN = 50046, MXT_EXP = 50047;
static const maxon::Int32 MXT_CLAMP = 50048, MXT_MIN = 50049, MXT_MAX = 50050, MXT_NORMALIZE = 50051, MXT_MAGNITUDE = 50052, MXT_DOTPRODUCT = 50053;
static const maxon::Int32 MXT_CROSSPRODUCT = 50054, MXT_TRANSFORMPOINT = 50055, MXT_TRANSFORMVECTOR = 50056, MXT_TRANSFORMNORMAL = 50057;
static const maxon::Int32 MXT_TRANSFORMMATRIX = 50058, MXT_NORMALMAP = 50059, MXT_TRANSPOSE = 50060, MXT_DETERMINANT = 50061;
static const maxon::Int32 MXT_INVERTMATRIX = 50062, MXT_INVERT = 50063, MXT_ROTATE2D = 50064, MXT_ROTATE3D = 50065, MXT_PLACE2D = 50066;
static const maxon::Int32 MXT_SAFEPOWER = 50067, MXT_REMAP = 50068, MXT_SMOOTHSTEP = 50069, MXT_COMBINE2_COLOR3FLOAT = 50070;
static const maxon::Int32 MXT_COMBINE2_VECTOR2VECTOR2 = 50071, MXT_LUMINANCE = 50072, MXT_RGBTOHSV = 50073, MXT_HSVTORGB = 50074;
static const maxon::Int32 MXT_CONTRAST = 50075, MXT_RANGE = 50076, MXT_HSVADJUST = 50077, MXT_SATURATE = 50078, MXT_PREMULT = 50079;
static const maxon::Int32 MXT_UNPREMULT = 50080, MXT_PLUS = 50081, MXT_MINUS = 50082, MXT_DIFFERENCE = 50083, MXT_BURN = 50084, MXT_DODGE = 50085;
static const maxon::Int32 MXT_SCREEN = 50086, MXT_OVERLAY = 50087, MXT_DISJOINTOVER = 50088, MXT_IN = 50089, MXT_MASK = 50090, MXT_MATTE = 50091;
static const maxon::Int32 MXT_OUT = 50092, MXT_OVER = 50093, MXT_INSIDE = 50094, MXT_OUTSIDE = 50095, MXT_MIX = 50096, MXT_IFGREATER = 50097;
static const maxon::Int32 MXT_IFGREATEREQ = 50098, MXT_IFEQUAL = 50099, MXT_SWITCH = 50100, MXT_EXTRACT2 = 50101, MXT_COMBINE2 = 50102;
static const maxon::Int32 MXT_COMBINE3 = 50103, MXT_COMBINE4 = 50104, MXT_EXTRACT4 = 50105, MXT_SEPARATE2 = 50106, MXT_SEPARATE3 = 50107;
static const maxon::Int32 MXT_SEPARATE4 = 50108, MXT_CONVERT = 50109, MXT_TRIPLANARPROJECTION = 50110, MXT_EXTRACT3 = 50111, MXT_NOT = 50112;
static const maxon::Int32 MXT_AND = 50113, MXT_OR = 50114, MXT_XOR = 50115, MXT_REFLECT = 50116, MXT_REFRACT = 50117, MXT_COLORCORRECT = 50118;
static const maxon::Int32 MXT_TRIANGLEWAVE = 50119, MXT_CREATEMATRIX = 50120, MXT_CREATEMATRIX3X3 = 50121, MXT_RANDOMFLOAT = 50122;
static const maxon::Int32 MXT_RANDOMCOLOR = 50123, MXT_BUMP = 50124, MXT_FRACT = 50125, MXT_VIEWDIRECTION = 50126, MXT_FACINGRATIO = 50127;
static const maxon::Int32 MXT_HEIGHTTONORMAL = 50128, MXT_GEOMCOLOR = 50129, MXT_GEOMPROPVALUE = 50130, MXT_IFGREATER_BOOL = 50131;
static const maxon::Int32 MXT_IFEQUAL_BOOL = 50132, MXT_IFGREATEREQ_BOOL = 50133, MXT_IFEQUAL_B = 50134, MXT_DISTANCE = 50135, MXT_FRACTAL2D = 50136;
static const maxon::Int32 MXT_LATLONGIMAGE = 50137, MXT_HEXTILEDIMAGE = 50138, MXT_HEXTILEDNORMALMAP = 50139, MXT_CONICAL_EDF = 50140;
static const maxon::Int32 MXT_GENERALIZED_SCHLICK_EDF = 50141, MXT_MEASURED_EDF = 50142, MXT_BLACKBODY = 50143, MXT_ROUGHNESS_DUAL = 50157;
static const maxon::Int32 MXT_ROUGHNESS_ANISOTROPY = 50158, MXT_GLOSSINESS_ANISOTROPY = 50159;
/// The texture nodes' pins the translation reads (OCTANE_P_*, already + 10000; the MaterialX input's name in upper case).
static const maxon::Int32 MXP_AMOUNT = 10006, MXP_CONTRAST = 10026, MXP_EXPOSURE = 10045, MXP_GAMMA = 10057, MXP_HUE = 10076, MXP_INDEX = 10080;
static const maxon::Int32 MXP_IN = 10082, MXP_LACUNARITY = 10090, MXP_STYLE = 10117, MXP_OCTAVES = 10121, MXP_OFFSET = 10122, MXP_POSITION = 10133;
static const maxon::Int32 MXP_ROTATE = 10203, MXP_SATURATION = 10208, MXP_SCALE = 10209, MXP_VALUE1 = 10238, MXP_VALUE2 = 10239, MXP_VALUE = 10240;
static const maxon::Int32 MXP_TEXCOORD = 10469, MXP_IN1 = 10527, MXP_IN2 = 10528, MXP_GAIN = 10568, MXP_IN3 = 10573, MXP_IN4 = 10574;
static const maxon::Int32 MXP_COLORSPACE = 10616, MXP_DOCLAMP = 10628, MXP_SPACE = 10645, MXP_INLOW = 10662, MXP_INHIGH = 10663, MXP_OUTLOW = 10664;
static const maxon::Int32 MXP_OUTHIGH = 10665, MXP_GLOSSINESS = 10711, MXP_AMPLITUDE = 10721, MXP_UADDRESSMODE = 10779, MXP_VADDRESSMODE = 10780;
static const maxon::Int32 MXP_LIFT = 10848, MXP_PIVOT = 10849, MXP_LUMACOEFFS = 11023, MXP_UVTILING = 12578, MXP_UVOFFSET = 12579, MXP_FILE = 12599;
static const maxon::Int32 MXP_CENTER = 12601, MXP_DEFAULT = 12602, MXP_DIMINISH = 12603, MXP_FG = 12604, MXP_IN5 = 12605, MXP_JITTER = 12613;
static const maxon::Int32 MXP_VALUEB = 12616, MXP_VALUEBL = 12617, MXP_VALUEBR = 12618, MXP_VALUEL = 12619, MXP_VALUER = 12620, MXP_VALUET = 12621;
static const maxon::Int32 MXP_VALUETL = 12622, MXP_VALUETR = 12623, MXP_MIX = 12624, MXP_LOW = 12625, MXP_HIGH = 12626, MXP_WHICH = 12627;
static const maxon::Int32 MXP_INX = 12628, MXP_INY = 12629, MXP_BG = 12630, MXP_OPERATIONORDER = 12639;

/// The MaterialX node types by MaterialX's own names, for the console.
struct OctaneMaterialXName { maxon::Int32 type; const maxon::Char* name; };
static const OctaneMaterialXName OCTANE_MATERIALX_NAMES[] = {
	{ 50145, "layer" }, { 50146, "mix" }, { 50147, "add" }, { 50148, "multiply" }, { 50149, "translucent_bsdf" }, { 50150, "subsurface_bsdf" },
	{ 50151, "absorption_vdf" }, { 50152, "anisotropic_vdf" }, { 50153, "oren_nayar_diffuse_bsdf" }, { 50154, "sheen_bsdf" },
	{ 50155, "burley_diffuse_bsdf" }, { 50156, "generalized_schlick_bsdf" }, { 50160, "dielectric_bsdf" }, { 50161, "conductor_bsdf" },
	{ 50001, "image" }, { 50002, "tiledimage" }, { 50003, "constant" }, { 50004, "ramplr" }, { 50005, "ramptb" }, { 50006, "ramp4" },
	{ 50007, "splitlr" }, { 50008, "splittb" }, { 50009, "noise2d" }, { 50010, "noise3d" }, { 50011, "fractal3d" }, { 50012, "cellnoise2d" },
	{ 50013, "cellnoise3d" }, { 50014, "worleynoise2d" }, { 50015, "worleynoise3d" }, { 50016, "position" }, { 50017, "normal" }, { 50018, "tangent" },
	{ 50019, "bitangent" }, { 50020, "texcoord" }, { 50021, "frame" }, { 50022, "time" }, { 50023, "updirection" }, { 50024, "add" },
	{ 50026, "subtract" }, { 50027, "transformmatrix3x3" }, { 50028, "divide" }, { 50029, "combine2_vector2float" }, { 50030, "multiply" },
	{ 50031, "combine2_vector3float" }, { 50032, "modulo" }, { 50033, "absval" }, { 50034, "sign" }, { 50035, "floor" }, { 50036, "ceil" },
	{ 50037, "round" }, { 50038, "power" }, { 50039, "sin" }, { 50040, "cos" }, { 50041, "tan" }, { 50042, "asin" }, { 50043, "acos" },
	{ 50044, "atan2" }, { 50045, "sqrt" }, { 50046, "ln" }, { 50047, "exp" }, { 50048, "clamp" }, { 50049, "min" }, { 50050, "max" },
	{ 50051, "normalize" }, { 50052, "magnitude" }, { 50053, "dotproduct" }, { 50054, "crossproduct" }, { 50055, "transformpoint" },
	{ 50056, "transformvector" }, { 50057, "transformnormal" }, { 50058, "transformmatrix" }, { 50059, "normalmap" }, { 50060, "transpose" },
	{ 50061, "determinant" }, { 50062, "invertmatrix" }, { 50063, "invert" }, { 50064, "rotate2d" }, { 50065, "rotate3d" }, { 50066, "place2d" },
	{ 50067, "safepower" }, { 50068, "remap" }, { 50069, "smoothstep" }, { 50070, "combine2_color3float" }, { 50071, "combine2_vector2vector2" },
	{ 50072, "luminance" }, { 50073, "rgbtohsv" }, { 50074, "hsvtorgb" }, { 50075, "contrast" }, { 50076, "range" }, { 50077, "hsvadjust" },
	{ 50078, "saturate" }, { 50079, "premult" }, { 50080, "unpremult" }, { 50081, "plus" }, { 50082, "minus" }, { 50083, "difference" },
	{ 50084, "burn" }, { 50085, "dodge" }, { 50086, "screen" }, { 50087, "overlay" }, { 50088, "disjointover" }, { 50089, "in" }, { 50090, "mask" },
	{ 50091, "matte" }, { 50092, "out" }, { 50093, "over" }, { 50094, "inside" }, { 50095, "outside" }, { 50096, "mix" }, { 50097, "ifgreater" },
	{ 50098, "ifgreatereq" }, { 50099, "ifequal" }, { 50100, "switch" }, { 50101, "extract2" }, { 50102, "combine2" }, { 50103, "combine3" },
	{ 50104, "combine4" }, { 50105, "extract4" }, { 50106, "separate2" }, { 50107, "separate3" }, { 50108, "separate4" }, { 50109, "convert" },
	{ 50110, "triplanarprojection" }, { 50111, "extract3" }, { 50112, "not" }, { 50113, "and" }, { 50114, "or" }, { 50115, "xor" },
	{ 50116, "reflect" }, { 50117, "refract" }, { 50118, "colorcorrect" }, { 50119, "trianglewave" }, { 50120, "creatematrix" },
	{ 50121, "creatematrix3x3" }, { 50122, "randomfloat" }, { 50123, "randomcolor" }, { 50124, "bump" }, { 50125, "fract" }, { 50126, "viewdirection" },
	{ 50127, "facingratio" }, { 50128, "heighttonormal" }, { 50129, "geomcolor" }, { 50130, "geompropvalue" }, { 50131, "ifgreater_bool" },
	{ 50132, "ifequal_bool" }, { 50133, "ifgreatereq_bool" }, { 50134, "ifequal_b" }, { 50135, "distance" }, { 50136, "fractal2d" },
	{ 50137, "latlongimage" }, { 50138, "hextiledimage" }, { 50139, "hextilednormalmap" }, { 50140, "conical_edf" },
	{ 50141, "generalized_schlick_edf" }, { 50142, "measured_edf" }, { 50143, "blackbody" }, { 50157, "roughness_dual" },
	{ 50158, "roughness_anisotropy" }, { 50159, "glossiness_anisotropy" } };

/// MaterialX's name of the node type @p type ("worleynoise2d"), or nullptr when it is no MaterialX node.
inline const maxon::Char* OctaneMaterialXNodeName(maxon::Int32 type)
{
	for (const OctaneMaterialXName& entry : OCTANE_MATERIALX_NAMES)
	{
		if (entry.type == type)
			return entry.name;
	}
	return nullptr;
}

// --- Hair material (description/HairMaterial.h, an enum from 2600; its description is made at run time and was dumped) --------
/// HAIRMAT_ALBEDO_LINK and _COLOR (0.1), _MELANIN_LINK and _VALUE, _PHEOMELANIN_LINK and _VALUE, _MODE (0 Albedo, the default,
/// 1 Melanin + Pheomelanin), the longitudinal roughness's link and value (0.2), the azimuthal's (0.2), the offset's (0), the material
/// layer, the switches of the groups (albedo/specular, melanin, roughness), the specular colour's link and value (white), the IOR
/// (1.55), the randomness (frequency, offset X and Y, intensity, albedo and its link), the opacity's link and value, the emission, the
/// switches of IOR, randomness, opacity, emission and the material layer, the IOR's link.
static const maxon::Int32 HAIRMAT_ALBEDO_LINK = 2600, HAIRMAT_ALBEDO = 2601, HAIRMAT_MELANIN_LINK = 2602, HAIRMAT_MELANIN = 2603;
static const maxon::Int32 HAIRMAT_PHEOMELANIN_LINK = 2604, HAIRMAT_PHEOMELANIN = 2605, HAIRMAT_MODE = 2606, HAIRMAT_LONG_ROUGHNESS_LINK = 2607;
static const maxon::Int32 HAIRMAT_LONG_ROUGHNESS = 2608, HAIRMAT_AZIM_ROUGHNESS_LINK = 2609, HAIRMAT_AZIM_ROUGHNESS = 2610, HAIRMAT_OFFSET_LINK = 2611;
static const maxon::Int32 HAIRMAT_OFFSET = 2612, HAIRMAT_MATERIAL_LAYER = 2613, HAIRMAT_USE_ALBEDO = 2614, HAIRMAT_USE_MELANIN = 2615;
static const maxon::Int32 HAIRMAT_USE_ROUGHNESS = 2616, HAIRMAT_SPECULAR_LINK = 2617, HAIRMAT_SPECULAR = 2618, HAIRMAT_IOR = 2619;
static const maxon::Int32 HAIRMAT_RANDOM_FREQUENCY = 2620, HAIRMAT_RANDOM_INTENSITY = 2623, HAIRMAT_RANDOM_ALBEDO = 2624;
static const maxon::Int32 HAIRMAT_RANDOM_ALBEDO_LINK = 2625, HAIRMAT_OPACITY_LINK = 2626, HAIRMAT_OPACITY = 2627, HAIRMAT_EMISSION = 2628;
static const maxon::Int32 HAIRMAT_USE_IOR = 2632, HAIRMAT_USE_RANDOMNESS = 2633, HAIRMAT_USE_OPACITY = 2634, HAIRMAT_USE_EMISSION = 2635;
static const maxon::Int32 HAIRMAT_USE_MATERIAL_LAYER = 2636, HAIRMAT_IOR_LINK = 2637;
static const maxon::Int32 HAIRMAT_MODE_ALBEDO = 0, HAIRMAT_MODE_MELANIN = 1;

// --- Standard Surface (description/StandardSurface.h) ---------------------------------------------------------
/// Each input a value (STDMAT_<input>_VAL or _FLOAT) and a link (_LINK) beside it.
static const maxon::Int32 STDMAT_BASE_WEIGHT = 2515, STDMAT_BASE_WEIGHT_LINK = 2516, STDMAT_BASE_COLOR = 2517, STDMAT_BASE_COLOR_LINK = 2518;
static const maxon::Int32 STDMAT_DIFFUSE_ROUGHNESS = 2519, STDMAT_DIFFUSE_ROUGHNESS_LINK = 2520, STDMAT_METALNESS = 2521, STDMAT_METALNESS_LINK = 2522;
static const maxon::Int32 STDMAT_SPECULAR_WEIGHT = 2523, STDMAT_SPECULAR_WEIGHT_LINK = 2524, STDMAT_SPECULAR_COLOR = 2525, STDMAT_SPECULAR_COLOR_LINK = 2526;
static const maxon::Int32 STDMAT_SPECULAR_ROUGHNESS = 2527, STDMAT_SPECULAR_ROUGHNESS_LINK = 2528, STDMAT_SPECULAR_IOR = 2529, STDMAT_SPECULAR_IOR_LINK = 2530;
static const maxon::Int32 STDMAT_SPECULAR_ANISOTROPY = 2531, STDMAT_SPECULAR_ANISOTROPY_LINK = 2532, STDMAT_SPECULAR_ROTATION = 2533, STDMAT_SPECULAR_ROTATION_LINK = 2534;
static const maxon::Int32 STDMAT_TRANSMISSION_WEIGHT = 2535, STDMAT_TRANSMISSION_WEIGHT_LINK = 2536, STDMAT_TRANSMISSION_COLOR = 2537;
static const maxon::Int32 STDMAT_TRANSMISSION_COLOR_LINK = 2538, STDMAT_TRANSMISSION_DEPTH = 2539, STDMAT_TRANSMISSION_SCATTER = 2541;
static const maxon::Int32 STDMAT_TRANSMISSION_ABBE = 2544, STDMAT_TRANSMISSION_EXTRA_ROUGHNESS = 2545, STDMAT_TRANSMISSION_PRIORITY = 2547;
static const maxon::Int32 STDMAT_SUBSURFACE_WEIGHT = 2549, STDMAT_SUBSURFACE_WEIGHT_LINK = 2550, STDMAT_SUBSURFACE_COLOR = 2551, STDMAT_SUBSURFACE_COLOR_LINK = 2552;
static const maxon::Int32 STDMAT_SUBSURFACE_RADIUS = 2553, STDMAT_SUBSURFACE_SCALE = 2555, STDMAT_SUBSURFACE_ANISOTROPY = 2556;
static const maxon::Int32 STDMAT_COATING_WEIGHT = 2557, STDMAT_COATING_WEIGHT_LINK = 2558, STDMAT_COATING_COLOR = 2559, STDMAT_COATING_COLOR_LINK = 2560;
static const maxon::Int32 STDMAT_COATING_ROUGHNESS = 2561, STDMAT_COATING_ROUGHNESS_LINK = 2562, STDMAT_COATING_IOR = 2563, STDMAT_COATING_ANISOTROPY = 2565;
static const maxon::Int32 STDMAT_COATING_BUMP_LINK = 2569, STDMAT_COATING_NORMAL_LINK = 2570;
static const maxon::Int32 STDMAT_SHEEN_WEIGHT = 2571, STDMAT_SHEEN_WEIGHT_LINK = 2572, STDMAT_SHEEN_COLOR = 2573, STDMAT_SHEEN_COLOR_LINK = 2574;
static const maxon::Int32 STDMAT_SHEEN_ROUGHNESS = 2575, STDMAT_SHEEN_ROUGHNESS_LINK = 2576;
static const maxon::Int32 STDMAT_EMISSION_WEIGHT = 2577, STDMAT_EMISSION_WEIGHT_LINK = 2578, STDMAT_EMISSION_COLOR = 2579, STDMAT_EMISSION_COLOR_LINK = 2580;
static const maxon::Int32 STDMAT_EMISSION_NODE = 2661;
static const maxon::Int32 STDMAT_FILM_THICKNESS = 2581, STDMAT_FILM_THICKNESS_LINK = 2582, STDMAT_FILM_IOR = 2583;
static const maxon::Int32 STDMAT_THIN_WALL = 2584, STDMAT_BUMP_LINK = 2585, STDMAT_BUMP_HEIGHT = 2663, STDMAT_NORMAL_LINK = 2586;
static const maxon::Int32 STDMAT_DISPLACEMENT_LINK = 2587, STDMAT_SMOOTH = 2588, STDMAT_ROUNDEDGE_LINK = 2590, STDMAT_OPACITY = 2591;
static const maxon::Int32 STDMAT_OPACITY_LINK = 2592, STDMAT_MATERIAL_LAYER = 2593;
/// "Diffuse BRDF model" in the dump (the .h calls 2628 STDMAT_BRDF_MODEL): 2 Oren-Nayar by default.
static const maxon::Int32 STDMAT_DIFFUSE_BRDF_MODEL = 2628;

// --- Shaders -----------------------------------------------------------------------------------------------
/// RGB Spectrum: RGBSPECTRUMSHADER_COLOR (RgbSpectrum.h). Float: FLOATTEXTURE_VALUE (FloatTexture.h).
static const maxon::Int32 OCTANE_RGB_COLOR = 1200;
static const maxon::Int32 OCTANE_FLOAT_VALUE = 1080;

/// Image Texture (ImageTexture.h): IMAGETEXTURE_FILE, _POWER_FLOAT, _POWER_LNK, _GAMMA (legacy gamma), _INVERT, _MODE ("Type":
/// 0 normal, 1 float, 2 alpha), _TRANSFORM_LINK, _PROJECTION_LINK, IMAGETEX_BORDER_MODE (U) and _V (0 wrap, 1 black, 2 white,
/// 3 clamp, 4 mirror), IMAGETEX_LINEAR_SPACE_INVERT, IMAGETEX_COLOR_SPACE (the dump's choices: 0 non-colour data, 1 sRGB, the
/// default, 2 linear sRGB, 3 ACES2065-1, 4 ACEScg, 6 linear sRGB + legacy gamma, 1000 OCIO), IMAGETEX_OCIO_CSPACE_STR.
static const maxon::Int32 IMAGETEX_FILE = 1100, IMAGETEX_POWER_LINK = 1101, IMAGETEX_GAMMA = 1102, IMAGETEX_INVERT = 1104, IMAGETEX_TYPE = 1105;
static const maxon::Int32 IMAGETEX_POWER = 1109, IMAGETEX_TRANSFORM_LINK = 1110, IMAGETEX_PROJECTION_LINK = 1111, IMAGETEX_BORDER_U = 1112;
static const maxon::Int32 IMAGETEX_LINEAR_INVERT = 1117, IMAGETEX_COLOR_SPACE = 1118, IMAGETEX_OCIO_SPACE = 1120, IMAGETEX_BORDER_V = 1122;
static const maxon::Int32 IMAGETEX_SPACE_NONCOLOR = 0, IMAGETEX_SPACE_SRGB = 1, IMAGETEX_SPACE_LINEAR = 2, IMAGETEX_SPACE_ACES2065 = 3;
static const maxon::Int32 IMAGETEX_SPACE_ACESCG = 4, IMAGETEX_SPACE_LEGACY_GAMMA = 6, IMAGETEX_SPACE_OCIO = 1000;

/// Transform (Transform.h): TRANSFORM_TYPE (0 2D, 1 3D rotation, 2 3D scale, 3 3D, 4 transform value, the default),
/// TRANSFORM_RX..RZ (degrees), _SX..SZ, _TX..TZ.
static const maxon::Int32 TRANSFORM_TYPE = 1264, TRANSFORM_RX = 1266, TRANSFORM_RY = 1267, TRANSFORM_RZ = 1268;
static const maxon::Int32 TRANSFORM_SX = 1269, TRANSFORM_SY = 1270, TRANSFORM_SZ = 1271, TRANSFORM_TX = 1272, TRANSFORM_TY = 1273, TRANSFORM_TZ = 1274;
/// Texture Projection (TextureProjection.h): TEX_PROJECTION_TYPE (2 mesh UV, the default; 0 box, 1 cylindrical, 3 perspective,
/// 4 spherical, 5 XYZ to UVW, 6 triplanar, ...), UVW_SET.
static const maxon::Int32 PROJECTION_TYPE = 1360, PROJECTION_TYPE_MESH_UV = 2, PROJECTION_UV_SET = 1388;
static const maxon::Int32 PROJECTION_TYPE_BOX = 0, PROJECTION_TYPE_CYLINDRICAL = 1, PROJECTION_TYPE_PERSPECTIVE = 3, PROJECTION_TYPE_SPHERICAL = 4;
static const maxon::Int32 PROJECTION_TYPE_XYZ = 5, PROJECTION_TYPE_TRIPLANAR = 6;
/// The projection's coordinate space (TEX_PROJECTION_COORD_SPACE: 0 world, 1 object, the default, 2 normal), its external
/// Transform link (TEX_PROJECTION_TRANSFORM_LINK) and its internal transform (TEX_PROJECTION_TRANSFORM_TYPE, R, S, T as the
/// Transform shader's: TEX_PROJECTION_R_X ... _T_Z).
static const maxon::Int32 PROJECTION_SPACE = 1361, PROJECTION_TRANSFORM_LINK = 1365, PROJECTION_TRANSFORM_TYPE = 1367;
static const maxon::Int32 PROJECTION_RX = 1369, PROJECTION_RY = 1370, PROJECTION_RZ = 1371, PROJECTION_SX = 1372, PROJECTION_SY = 1373, PROJECTION_SZ = 1374;
static const maxon::Int32 PROJECTION_TX = 1375, PROJECTION_TY = 1376, PROJECTION_TZ = 1377;

// --- The other shaders translated (0.4.0): plugin ids (c4d_symbols.h) and parameters (description/<file>.h) ----------------

/// Mix texture (ID_OCTANE_MIXTEXTURE, MixTexture.h): MIXTEXTURE_AMOUNT_FLOAT, _AMOUNT_LNK, _TEXTURE1, _TEXTURE2. Cosine mix
/// (ID_OCTANE_COSINEMIX_TEXTURE, CosineMixTexture.h) the same with its own ids.
static const maxon::Int32 OCTANE_MIX_TEXTURE = 1029505, MIX_AMOUNT = 1133, MIX_AMOUNT_LINK = 1130, MIX_TEXTURE1 = 1131, MIX_TEXTURE2 = 1132;
static const maxon::Int32 OCTANE_COSINE_MIX = 1029515, COSMIX_AMOUNT = 1063, COSMIX_AMOUNT_LINK = 1060, COSMIX_TEXTURE1 = 1061, COSMIX_TEXTURE2 = 1062;
/// Multiply (ID_OCTANE_MULTIPLY_TEXTURE), Add (ID_OCTANE_ADD_TEXTURE), Subtract (ID_OCTANE_SUBTRACT_TEXTURE): TEXTURE1, TEXTURE2
/// (MultiplyTexture.h, AddTexture.h, SubtractTexture.h).
static const maxon::Int32 OCTANE_MULTIPLY = 1029516, OCTANE_ADD = 1038877, OCTANE_SUBTRACT = 1038878, ARITH_TEXTURE1 = 1140, ARITH_TEXTURE2 = 1141;
/// Invert texture (ID_OCTANE_INVERT_TEXTURE, InvertTexture.h): INVERTTEXTURE_TEXTURE.
static const maxon::Int32 OCTANE_INVERT = 1029514, INVERT_TEXTURE = 1110;
/// Clamp texture (ID_OCTANE_CLAMP_TEXTURE, ClampTexture.h): the input, min and max, each a float with a link.
static const maxon::Int32 OCTANE_CLAMP = 1029511, CLAMP_INPUT = 1043, CLAMP_INPUT_LINK = 1040, CLAMP_MIN = 1044, CLAMP_MIN_LINK = 1041;
static const maxon::Int32 CLAMP_MAX = 1045, CLAMP_MAX_LINK = 1042;
/// Color correction (ID_OCTANE_COLORCORRECTION, ColorCorrection.h): COLORCOR_TEXTURE_LNK, _BRIGHTNESS_FLOAT and _LNK, _INVERT,
/// _HUE, _SATURATION, _GAMMA, _CONTRAST, _GAIN, _EXPOSURE, _MASK.
static const maxon::Int32 OCTANE_COLOR_CORRECTION = 1029512, CC_TEXTURE = 1050, CC_BRIGHTNESS = 1057, CC_BRIGHTNESS_LINK = 1052, CC_INVERT = 1051;
static const maxon::Int32 CC_HUE = 1058, CC_SATURATION = 1059, CC_GAMMA = 1055, CC_CONTRAST = 1060, CC_GAIN = 1061, CC_EXPOSURE = 1062, CC_MASK = 1063;
/// Gradient map (ID_OCTANE_GRADIENT_TEXTURE, GradientTexture.h): its mode (0 simple, 1 complex), interpolation (0 constant,
/// 1 linear, 2 smooth step, 3 Hermite), interpolation colour space (0 physical, 1 perceptual), input texture, the gradient (a
/// Cinema 4D GRADIENT), smoothing.
static const maxon::Int32 OCTANE_GRADIENT = 1029513, GRADMAP_MODE = 1138, GRADMAP_INTERPOLATION = 1301, GRADMAP_SPACE = 1302;
static const maxon::Int32 GRADMAP_INPUT = 1130, GRADMAP_GRADIENT = 1131;
/// Comparison (ID_OCTANE_COMPARE_TEXTURE, CompareTexture.h): inputs A and B, if true, if false, the operation (0 <, 1 >, 2 ==,
/// 3 !=, 4 <=, 5 >=).
static const maxon::Int32 OCTANE_COMPARE = 1038879, COMPARE_A = 1130, COMPARE_B = 1131, COMPARE_TRUE = 1132, COMPARE_FALSE = 1133, COMPARE_OPERATION = 1134;
/// The channel nodes (ChannelPicker.h, ChannelMerger.h, ChannelMapper.h, ChannelInverter.h; ID_OCTANE_CHN_PICK, _MERGE, _MAP,
/// _INVERT). Their conversions: 0 none, 1 RGB to HSV, 2 HSV to RGB, 3 RGB to HSL, 4 HSL to RGB, 7 RGB to xyY, 8 xyY to RGB,
/// 9 RGB to XYZ, 10 XYZ to RGB.
static const maxon::Int32 OCTANE_CHANNEL_PICKER = 1056190, PICKER_INPUT = 1200, PICKER_CHANNEL = 1201, PICKER_CONVERSION = 1202;
static const maxon::Int32 OCTANE_CHANNEL_MERGER = 1056189, MERGER_RED = 1230, MERGER_GREEN = 1231, MERGER_BLUE = 1232, MERGER_CONVERSION = 1233;
static const maxon::Int32 OCTANE_CHANNEL_MAPPER = 1056188, MAPPER_INPUT = 1200, MAPPER_RED = 1201, MAPPER_GREEN = 1202, MAPPER_BLUE = 1203;
static const maxon::Int32 OCTANE_CHANNEL_INVERTER = 1056191, CHANNEL_INVERTER_INPUT = 1220, CHANNEL_INVERTER_RED = 1221;
/// RefShader (ID_REFERANCE_SHADER, RefShader.h: REFSHADER_LINK), the reroutes (ID_OCTANE_WIRE_REROUTE, _SEND_REROUTE,
/// _RECEIVE_REROUTE: the input, or the Send node a Receive node reads, at 1110) and NodeGraph (ID_OCTANE_NODEGRAPH_TEXTURE,
/// NodeGraphTexture.h: its first output 1100).
static const maxon::Int32 OCTANE_REFSHADER = 1031605, REFSHADER_LINK = 1400;
static const maxon::Int32 OCTANE_WIRE_REROUTE = 1072106, OCTANE_SEND_REROUTE = 1072107, OCTANE_RECEIVE_REROUTE = 1072108, REROUTE_INPUT = 1110;
static const maxon::Int32 OCTANE_NODEGRAPH = 1038623, NODEGRAPH_OUTPUT = 1100;
/// Checks (ID_OCTANE_CHECKSMIX_TEXTURE, ChecksTexture.h): its Transform and Projection links.
static const maxon::Int32 OCTANE_CHECKS = 1029517, CHECKS_TRANSFORM_LINK = 1033, CHECKS_PROJECTION_LINK = 1034;
/// Falloff map (ID_OCTANE_FALLOFFMAP, FalloffMap.h): mode (0 normal vs eye ray, 1 normal vs vector 90 degrees, 2 normal vs vector
/// 180 degrees), minimum, maximum, skew factor, direction.
static const maxon::Int32 OCTANE_FALLOFF = 1029503, FALLOFF_MODE = 1163, FALLOFF_MIN = 1160, FALLOFF_MAX = 1161, FALLOFF_SKEW = 1162;
static const maxon::Int32 FALLOFF_DIRECTION = 1164;
/// Triplanar map (ID_OCTANE_TRIPLANAR, TriplanarMap.h): blend angle (degrees), single texture, the six textures (+X, -X, +Y,
/// -Y, +Z, -Z), the coordinate space (0 world, 1 object), its Transform link.
static const maxon::Int32 OCTANE_TRIPLANAR = 1038882, TRIPLANAR_BLEND = 1130, TRIPLANAR_SINGLE = 1139, TRIPLANAR_POS_X = 1131;
static const maxon::Int32 TRIPLANAR_SPACE = 1138, TRIPLANAR_TRANSFORM_LINK = 1137;
/// Random color texture (ID_OCTANE_RANDOMCOLOR, RandomColorTexture.h): RANDOMCOLOR_SEED.
static const maxon::Int32 OCTANE_RANDOM_COLOR = 1032069, RANDOM_COLOR_SEED = 1500;
/// UVW transform (ID_OCTANE_UVW_TRANSFORM, UVWTransform.h): the texture and its Transform link.
static const maxon::Int32 OCTANE_UVW_TRANSFORM = 1039678, UVW_TRANSFORM_TEXTURE = 1264, UVW_TRANSFORM_LINK = 1265;
/// Transform's rotation order (TRANSFORM_ROTATION_ORDER: 0 XYZ ... 5 ZYX) and the types it can have.
static const maxon::Int32 TRANSFORM_ORDER = 1265, TRANSFORM_TYPE_2D = 0, TRANSFORM_TYPE_3D_ROTATION = 1, TRANSFORM_TYPE_3D_SCALE = 2;
/// The Transform's "Lock Aspect Ratio" (TRANSFORM_SCL_LOCK, Transform.h): on by default, and then setting S.Y alone sets S.X and
/// S.Z too (measured in c4dpy: S.X 1/3 and S.Y 0.5 read back as 0.5, 0.5, 0.5). A converted
/// material switches it off before it scales (0.4.0: materials/octane_writer.cpp).
static const maxon::Int32 TRANSFORM_LOCK_ASPECT = 1275;
static const maxon::Int32 TRANSFORM_TYPE_3D = 3, TRANSFORM_TYPE_VALUE = 4;

/// Blackbody emission (ID_OCTANE_BLACKBODY_EMISSION, BlackBodyEmission.h; its description is made at run time and was dumped):
/// temperature (K), power (W), normalize, its "Texture" (the efficiency, a float of 0.025 by default) and the texture's link,
/// surface brightness, double sided, the temperature's hidden link, and the visibility switches.
static const maxon::Int32 OCTANE_BLACKBODY_EMISSION = 1029641, BB_TEMPERATURE = 2020, BB_POWER = 2021, BB_NORMALIZE = 2022;
static const maxon::Int32 BB_EFFICIENCY = 2038, BB_TEXTURE_LINK = 2024, BB_SURFACE_BRIGHTNESS = 2027, BB_DOUBLE_SIDED = 2034, BB_TEMPERATURE_LINK = 2043;
static const maxon::Int32 BB_POWER_LINK = 2039, BB_DISTRIBUTION_LINK = 2023, BB_VISIBLE_DIFFUSE = 2028, BB_VISIBLE_SPECULAR = 2032;
static const maxon::Int32 BB_TRANSPARENT = 2033, BB_CAST_SHADOWS = 2035, BB_VISIBLE_SCATTERING = 2037, BB_KEEP_INSTANCE_POWER = 2036;
/// Texture emission (ID_OCTANE_TEXTURE_EMISSION, TextureEmission.h; run time, dumped): its "Texture" (a colour, 0.025 by default)
/// and link, power, surface brightness, double sided, and the switches.
static const maxon::Int32 OCTANE_TEXTURE_EMISSION = 1029642, TE_COLOR = 2184, TE_TEXTURE_LINK = 2170, TE_POWER = 2171, TE_SURFACE_BRIGHTNESS = 2175;
static const maxon::Int32 TE_DOUBLE_SIDED = 2180, TE_POWER_LINK = 2186, TE_DISTRIBUTION_LINK = 2172, TE_VISIBLE_DIFFUSE = 2177, TE_VISIBLE_SPECULAR = 2178;
static const maxon::Int32 TE_TRANSPARENT = 2179, TE_CAST_SHADOWS = 2181, TE_VISIBLE_SCATTERING = 2183, TE_KEEP_INSTANCE_POWER = 2182;
/// Round edges (ID_OCTANE_ROUNDEDGES, RoundEdges.h; run time, dumped): mode (0 off, 1 fast, 2 accurate, 3 convex, 4 concave),
/// radius, roundness, samples (a real), consider other objects.
static const maxon::Int32 OCTANE_ROUND_EDGES = 1053013, ROUND_MODE = 2603, ROUND_RADIUS = 2600, ROUND_ROUNDNESS = 2604, ROUND_SAMPLES = 2606;
static const maxon::Int32 ROUND_OTHERS = 2605;

// --- The procedural textures and the textures that read the geometry (0.4.0): plugin ids (c4d_symbols.h) and parameters ----------------

/// Noise texture (ID_OCTANE_NOISE_TEXTURE, NoiseTexture.h): NOISE_POWER_LNK, NOISE_OMEGA_LNK, NOISE_TRANSFORM_LINK, _PROJECTION_LINK,
/// NOISE_OCTAVES (an int, 1..16), NOISE_TYPE (0 Perlin, 1 Turbulence, 2 Circular, 3 Chips, 4 Voronoi), NOISE_INVERT, NOISE_POWER_FLOAT,
/// NOISE_OMEGA_FLOAT, NOISE_GAMMA, NOISE_CONTRAST (0.01 by default, dumped).
static const maxon::Int32 OCTANE_NOISE = 1033698, NOISE_POWER_LINK = 1220, NOISE_OMEGA_LINK = 1222, NOISE_TRANSFORM_LINK = 1223;
static const maxon::Int32 NOISE_PROJECTION_LINK = 1224, NOISE_OCTAVES = 1225, NOISE_TYPE = 1226, NOISE_INVERT = 1227, NOISE_POWER = 1228;
static const maxon::Int32 NOISE_OMEGA = 1230, NOISE_GAMMA = 1231, NOISE_CONTRAST = 1232;
static const maxon::Int32 NOISE_TYPE_PERLIN = 0, NOISE_TYPE_TURBULENCE = 1, NOISE_TYPE_CIRCULAR = 2, NOISE_TYPE_CHIPS = 3, NOISE_TYPE_VORONOI = 4;
/// Turbulence texture (ID_OCTANE_TURBULENCE_TEXTURE, TurbulenceTexture.h): TURBULENCE_POWER_LNK, _OFFSET_LNK, _OCTAVE1 (the octaves, a
/// real), _OMEGA_LNK, _SCALEX..Z (hidden, 1), _TRANSFORM_LINK, _PROJECTION_LINK, _POWER_FLOAT, _OFFSET_FLOAT, _OMEGA_FLOAT, _USETURB,
/// _INVERT, _GAMMA.
static const maxon::Int32 OCTANE_TURBULENCE = 1029522, TURB_POWER_LINK = 1220, TURB_OFFSET_LINK = 1221, TURB_OCTAVES = 1222, TURB_OMEGA_LINK = 1224;
static const maxon::Int32 TURB_SCALE_X = 1225, TURB_TRANSFORM_LINK = 1228, TURB_PROJECTION_LINK = 1231, TURB_POWER = 1232, TURB_OFFSET = 1233;
static const maxon::Int32 TURB_OMEGA = 1234, TURB_USE_TURBULENCE = 1237, TURB_INVERT = 1238, TURB_GAMMA = 1239;
/// Marble texture (ID_OCTANE_MARBLE_TEXTURE, MarbleTexture.h): MARBLE_POWER_LNK, _OFFSET_LNK, _OCTAVE1 (a real), _OMEGA_LNK, _VARIANCE_LNK,
/// _SCALEX..Z (hidden), _TRANSFORM_LINK, _POWER_FLOAT, _OFFSET_FLOAT, _OMEGA_FLOAT, _VARIANCE_FLOAT, _PROJECTION_LINK.
static const maxon::Int32 OCTANE_MARBLE = 1029523, MARBLE_POWER_LINK = 1120, MARBLE_OFFSET_LINK = 1122, MARBLE_OCTAVES = 1123, MARBLE_OMEGA_LINK = 1124;
static const maxon::Int32 MARBLE_VARIANCE_LINK = 1125, MARBLE_SCALE_X = 1126, MARBLE_TRANSFORM_LINK = 1130, MARBLE_POWER = 1131, MARBLE_OFFSET = 1132;
static const maxon::Int32 MARBLE_OMEGA = 1133, MARBLE_VARIANCE = 1134, MARBLE_PROJECTION_LINK = 1135;
/// Ridged fractal texture (ID_OCTANE_RIDGEDFRACTAL_TEXTURE, ridgedFractal.h): RGFRACTAL_POWER_LNK, _OFFSET_LNK, _OCTAVE1 (a real),
/// _LACUNARITY_LNK, _SCALEX..Z (hidden), _TRANSFORM_LINK, _POWER_FLOAT (0.9 by default), _OFFSET_FLOAT, _LACUNARITY_FLOAT (0..1, 0.5),
/// _PROJECTION_LINK.
static const maxon::Int32 OCTANE_RIDGED = 1029518, RIDGED_POWER_LINK = 1210, RIDGED_OFFSET_LINK = 1211, RIDGED_OCTAVES = 1212, RIDGED_LACUNARITY_LINK = 1214;
static const maxon::Int32 RIDGED_SCALE_X = 1215, RIDGED_TRANSFORM_LINK = 1218, RIDGED_POWER = 1219, RIDGED_OFFSET = 1220, RIDGED_LACUNARITY = 1221;
static const maxon::Int32 RIDGED_PROJECTION_LINK = 1222;
/// Cinema 4D noise (ID_OCTANE_C4DNOISE_TEX, C4DNoiseTexture.h): C4DNOISE_POWER_FLOAT and _LNK, _NOISE (Octane's numbering, 0 Box to 30
/// Gaseous: C4DNOISE_NOISE_*), _OCTAVES, _LACUNARITY, _GAIN, _GLOBAL_SCALE, _SCALE (a vector), _TRANSFORM_LINK, _PROJECTION_LINK, _TIME,
/// _ABSOLUTE, _USE_4D, _SAMPLERADIUS, _SEED.
static const maxon::Int32 OCTANE_C4D_NOISE = 1058853, C4DNOISE_POWER = 2000, C4DNOISE_POWER_LINK = 2001, C4DNOISE_TYPE = 2002, C4DNOISE_OCTAVES = 2003;
static const maxon::Int32 C4DNOISE_LACUNARITY = 2004, C4DNOISE_GAIN = 2005, C4DNOISE_GLOBAL_SCALE = 2006, C4DNOISE_SCALE = 2007;
static const maxon::Int32 C4DNOISE_TRANSFORM_LINK = 2008, C4DNOISE_PROJECTION_LINK = 2009, C4DNOISE_TIME = 2010, C4DNOISE_ABSOLUTE = 2011;
static const maxon::Int32 C4DNOISE_SAMPLE_RADIUS = 2013, C4DNOISE_SEED = 2014;
/// Sine wave texture (ID_OCTANE_SINEWAVE_TEXTURE, SineWaveTexture.h): SINEWAVE_OFFSET (a link), SINEWAVE_TYPE (0 sine, 1 triangle, 2 saw),
/// _TRANSFORM_LINK, _PROJECTION_LINK. Saw wave (ID_OCTANE_SAWWAVE_TEXTURE) and Triangle wave (ID_OCTANE_TRIANGLEWAVE_TEXTURE) do not
/// register in 2027; they are taken as the Sine wave of their type.
static const maxon::Int32 OCTANE_SINE_WAVE = 1029520, OCTANE_SAW_WAVE = 1029519, OCTANE_TRIANGLE_WAVE = 1029521;
static const maxon::Int32 SINEWAVE_OFFSET = 1250, SINEWAVE_TYPE = 1261, SINEWAVE_TRANSFORM_LINK = 1262, SINEWAVE_PROJECTION_LINK = 1263;
/// Dirt texture (ID_OCTANE_DIRT_TEXTURE, DirtTexture.h; its description is made at run time and was dumped): DIRT_STRENGTH, _DETAILS,
/// _RADIUS (document units, measured), _INVERT_NORMAL, _TOLERANCE, _RADIUSMAP_LINK, _SPREAD, _DISTRIBUTION, _BIAS, _BIAS_COORD_SPACE
/// (1 normal space, the default), _INCLUDE_OBJ_MODE (0 all, 1 self, 2 others).
static const maxon::Int32 OCTANE_DIRT = 1029975, DIRT_STRENGTH = 1240, DIRT_DETAILS = 1241, DIRT_RADIUS = 1242, DIRT_INVERT_NORMAL = 1243;
static const maxon::Int32 DIRT_TOLERANCE = 1244, DIRT_RADIUS_LINK = 1245, DIRT_SPREAD = 1247, DIRT_DISTRIBUTION = 1248, DIRT_BIAS = 1249;
static const maxon::Int32 DIRT_BIAS_SPACE = 1250, DIRT_INCLUDE = 1251;
/// Curvature texture (ID_OCTANE_CURVATURE_TEX, CurvatureTexture.h; run time, dumped): CURVATURE_STRENGTH, _MODE (1 concavity, 2 convexity,
/// the default, 3 all), _RADIUS (document units, 100 by default), _TOLERANCE, _RADIUSMAP_LINK, _SPREAD, _OFFSET, _INVERT_NORMAL,
/// _INCLUDE_OBJ_MODE.
static const maxon::Int32 OCTANE_CURVATURE = 1057004, CURVATURE_STRENGTH = 1240, CURVATURE_MODE = 1241, CURVATURE_RADIUS = 1242;
static const maxon::Int32 CURVATURE_TOLERANCE = 1243, CURVATURE_RADIUS_LINK = 1244, CURVATURE_SPREAD = 1246, CURVATURE_OFFSET = 1247;
static const maxon::Int32 CURVATURE_INVERT_NORMAL = 1248, CURVATURE_INCLUDE = 1250;
/// W coordinate (ID_OCTANE_WCOORDINATE, WCoordinate.h: no parameters) and Polygon side (ID_OCTANE_POLYGONSIDE, PolygonSide.h:
/// SIDE_INVERT).
static const maxon::Int32 OCTANE_W_COORDINATE = 1038090, OCTANE_POLYGON_SIDE = 1034143, POLYGON_SIDE_INVERT = 3020;

// --- Lights and environments (0.4.0) -----------------------------------------------------------------
// Types and defaults read from the tags' run-time descriptions and containers in c4dpy.

/// The Octane Light tag (ID_OCTANE_LIGHT_TAG) on a Cinema 4D light, and its parameters (octaneLightTag.h, an enum from 1150):
/// LIGHTTAG_POWER (W), _BB_TEMPERATURE (K), _NORMALIZE, _DISTRIBUTION (a link: an IES file's Image Texture, a spotlight
/// distribution), _EFFIC_OR_TEX (the "Texture": a link only), _SAMPL_RATE, _OPACITY, OCT_LIGHTTAG_TYPE_SELECT (0 Blackbody,
/// 1 Texture), _USELIGHT_PARAMS ("Use light color"), _ENABLE, _VIS_GEN (general visibility 0..1), _VIS_CAM, _VIS_SHADOW,
/// _LIGHT_PASSID, _SURFACE_BRIGHTNESS, _VISIBLE_ON_DIFFUSE, _TRANSPARENT_EMISSION, _VISIBLE_ON_SPECULAR, _CAST_SHADOWS,
/// _DOUBLE_SIDED, _KEEP_INSTANCE_POWER, _MEDIUMSHD_LNK (the light's medium: the "volumetric" of Octane's spot command),
/// _BARN_DOORS and its size and four angles, _USE_PRIMITIVE ("Light type": 0 Default, 1 Use primitives, the default,
/// 2 Use analytics), _OBJECT_MOBLUR, the analytic light's spread angle, cutoff hardness, falloff radius and normalize power,
/// _USE_IN_POST_VOLUME, _NOT_TOON_LIGHT (hidden; set by the Directional command), _DIR_SPREAD_ANGLE (degrees), _ANALYTIC_
/// LIGHT_NORMALIZE, _VISIBLE_ON_SCATTERING, _TRACE_SETS (a text). LIGHTTAG_EXCLUSION_MODE and _LIST (1184, 1185) are not
/// in the tag's description nor its container at run time (measured): Octane has no light list of its own on the tag.
static const maxon::Int32 OCTANE_LIGHT_TAG = 1029526;
static const maxon::Int32 LIGHTTAG_POWER = 1151, LIGHTTAG_TEMPERATURE = 1152, LIGHTTAG_NORMALIZE = 1153, LIGHTTAG_DISTRIBUTION = 1154;
static const maxon::Int32 LIGHTTAG_TEXTURE = 1155, LIGHTTAG_OPACITY = 1158, LIGHTTAG_TYPE = 1159, LIGHTTAG_USE_LIGHT_COLOR = 1160;
static const maxon::Int32 LIGHTTAG_ENABLE = 1161, LIGHTTAG_VIS_GENERAL = 1162, LIGHTTAG_VIS_CAMERA = 1163, LIGHTTAG_VIS_SHADOW = 1164;
static const maxon::Int32 LIGHTTAG_PASS_ID = 1165, LIGHTTAG_SURFACE_BRIGHTNESS = 1166, LIGHTTAG_VISIBLE_DIFFUSE = 1167;
static const maxon::Int32 LIGHTTAG_TRANSPARENT_EMISSION = 1169, LIGHTTAG_VISIBLE_SPECULAR = 1170, LIGHTTAG_CAST_SHADOWS = 1171;
static const maxon::Int32 LIGHTTAG_DOUBLE_SIDED = 1172, LIGHTTAG_KEEP_INSTANCE_POWER = 1175, LIGHTTAG_MEDIUM = 1176, LIGHTTAG_BARN_DOORS = 1177;
static const maxon::Int32 LIGHTTAG_BARN_DOOR_SIZE = 1178, LIGHTTAG_BARN_DOOR_ANGLE1 = 1179, LIGHTTAG_PRIMITIVE = 1183, LIGHTTAG_MOTION = 1188;
static const maxon::Int32 LIGHTTAG_ANALYTIC_SPREAD = 1191, LIGHTTAG_ANALYTIC_HARDNESS = 1192, LIGHTTAG_ANALYTIC_FALLOFF = 1193;
static const maxon::Int32 LIGHTTAG_POST_VOLUME = 1194, LIGHTTAG_NOT_TOON = 1195, LIGHTTAG_DIRECTIONAL_SPREAD = 1196, LIGHTTAG_ANALYTIC_NORMALIZE = 1197;
static const maxon::Int32 LIGHTTAG_VISIBLE_SCATTERING = 1198, LIGHTTAG_TRACE_SETS = 1199;
static const maxon::Int32 LIGHTTAG_TYPE_TEXTURE = 1, LIGHTTAG_PRIMITIVE_ANALYTIC = 2;
/// The Spotlight distribution (ID_OCTANE_SPOTLIGHT_DIST_TEX, SpotlightDistribution.h), linked into the Light tag's "Distribution"
/// (0.5.0: scene/octane_light.cpp): its orientation (SPOTDIST_TEX_ORIENT: 0 in a new shader, rendered as 1; 1 the surface normal,
/// 2 a direction in world space, 3 a direction in the light's space, 4 a target point in world space, which its description's menu
/// lacks, 5 a target point in the light's space), the direction or target (a vector, (0, -1, 0) in a new shader), the cone angle (the
/// full angle in degrees, 60) and the hardness (0.75); defaults read from a new shader in c4dpy.
static const maxon::Int32 OCTANE_SPOTLIGHT_DISTRIBUTION = 1056196, SPOTDIST_ORIENTATION = 1140, SPOTDIST_VECTOR = 1141, SPOTDIST_CONE = 1142;
static const maxon::Int32 SPOTDIST_HARDNESS = 1143, SPOTDIST_DIRECTION_WORLD = 2, SPOTDIST_DIRECTION_OBJECT = 3, SPOTDIST_TARGET_WORLD = 4;
static const maxon::Int32 SPOTDIST_TARGET_OBJECT = 5;

/// The Environment tag (ID_OCTANE_ENVIRONMENT_TAG) on a Sky object (octaneEnvironmentTag.h, an enum from 1150): ENVIRONMENTTAG_
/// TEXTURE (a link: RGB Spectrum, Float, an Image Texture), _POWER, _ROTX and _ROTY (turns, -1..1: measured, offsets of the
/// picture's U and V), _IMPORTANCE (importance sampling), ENVTAG_MEDIUM, ENVTAG_VIS_BACKPLATE, _VIS_REFLECT, _VIS_REFRACT, ENVTAG_
/// SLOT (0 primary, 1 visible environment; absent from the container of a new tag: primary), ENVTAG_AO_TEXTURE, ENVTAG_CAST_PHOTON,
/// and the environment's exclusion list (ENVTAG_EXCLUSION_LIST 100000, ENVTAG_EXCLUSION_MODE 100001: 0 include, 1 exclude).
static const maxon::Int32 OCTANE_ENVIRONMENT_TAG = 1029643;
static const maxon::Int32 ENVTAG_TEXTURE = 1150, ENVTAG_POWER = 1151, ENVTAG_ROTX = 1154, ENVTAG_ROTY = 1155, ENVTAG_MEDIUM = 1157;
static const maxon::Int32 ENVTAG_VIS_BACKPLATE = 1159, ENVTAG_VIS_REFLECT = 1160, ENVTAG_VIS_REFRACT = 1161, ENVTAG_SLOT = 1162, ENVTAG_AO_TEXTURE = 1163;
static const maxon::Int32 ENVTAG_EXCLUSION_LIST = 100000, ENVTAG_EXCLUSION_MODE = 100001;
static const maxon::Int32 ENVTAG_SLOT_PRIMARY = 0, ENVTAG_SLOT_VISIBLE = 1;

/// The Daylight tag (ID_OCTANE_DAYLIGHT_TAG) on an infinite light (OctaneDayLightTag.h, an enum from 1230): turbidity, power,
/// north offset (turns), model (0 Preetham, 1 Octane, the default, 2 Nishita, 3 Hosek-Wilkie), sky colour, sun colour, sun size,
/// the medium, the visible environment's switches and slot, the ground colour and angles, the planetary type (DAYLIGHTTAG_ENV_TYPE
/// 1249: 0 daylight, 1 planetary), the sun intensity.
static const maxon::Int32 OCTANE_DAYLIGHT_TAG = 1029754;
static const maxon::Int32 DAYLIGHT_TURBIDITY = 1230, DAYLIGHT_POWER = 1231, DAYLIGHT_NORTH = 1232, DAYLIGHT_MODEL = 1233, DAYLIGHT_SKY_COLOR = 1234;
static const maxon::Int32 DAYLIGHT_SUN_COLOR = 1235, DAYLIGHT_SUN_SIZE = 1236, DAYLIGHT_MEDIUM = 1240, DAYLIGHT_VIS_BACKPLATE = 1242;
static const maxon::Int32 DAYLIGHT_VIS_REFLECT = 1243, DAYLIGHT_VIS_REFRACT = 1244, DAYLIGHT_SLOT = 1245, DAYLIGHT_GROUND_COLOR = 1246;
static const maxon::Int32 DAYLIGHT_ENV_TYPE = 1249, DAYLIGHT_SUN_INTENSITY = 1261;
static const maxon::Int32 DAYLIGHT_MODEL_PREETHAM = 0, DAYLIGHT_MODEL_OCTANE = 1, DAYLIGHT_MODEL_NISHITA = 2, DAYLIGHT_MODEL_HOSEK = 3;

/// The render settings' "C4D Light Linking" switch of the path-tracing kernel (vprenderer.h: SET_PATHTRACE_C4D_LIGHT_LINKING), and
/// those of the direct-light, photon and PMC kernels (SET_DIRECT_, SET_PHOTON_, SET_PMC_C4D_LIGHT_LINKING): Octane follows a
/// Cinema 4D light's Project tab only with it on. The kernel (SET_KERNEL_TYPE 3001: 1 direct light, 2 path tracing, 3 PMC,
/// 4 photon tracing).
static const maxon::Int32 OCTANE_KERNEL = 3001, OCTANE_KERNEL_DIRECT = 1, OCTANE_KERNEL_PMC = 3, OCTANE_KERNEL_PHOTON = 4;
static const maxon::Int32 OCTANE_DIRECT_LIGHT_LINKING = 3801, OCTANE_PATH_LIGHT_LINKING = 3802, OCTANE_PHOTON_LIGHT_LINKING = 3803;
static const maxon::Int32 OCTANE_PMC_LIGHT_LINKING = 3804;
/// The document's container of Octane's own settings (Octane's example script reads its kernel there).
static const maxon::Int32 OCTANE_DOCUMENT_SETTINGS = 1029499;

// --- The Scatter and the volume object (0.4.0) ------------------------------------------------------
// Read from ScatterObject.h, volumeobject.h, VolumeMedium.h and VolumeGradient.res; the media's descriptions are made at run time
// and were dumped (Volume Medium 1036940, Volume Gradient 1036942).

/// The Octane Scatter (ID_SCATTER_OBJECT, ScatterObject.h, an enum from 10000): its surface, the distribution (0 Vertex,
/// 1 Surface, 3 CSV file in the menu; 2 Poisson, 4 Particle and 5 UV only in the .h), the count, the display (viewport only; with
/// "Object", 4, its cache holds one render instance per copy), the effector list. Its copies are read from its MoGraph data
/// (scene/octane_scatter.h).
static const maxon::Int32 OCTANE_SCATTER_OBJECT = 1035961;
static const maxon::Int32 INSTANCER_SURFACE = 10000, INSTANCER_DISTR_TYPE = 10002, INSTANCER_COUNT = 10004, INSTANCER_DISP_TYPE = 10005;
static const maxon::Int32 INSTANCER_EFFECTOR_LINKS = 10050, INSTANCER_CSV_FILE = 10042;
static const maxon::Int32 INSTANCER_DISTR_VERTEX = 0, INSTANCER_DISTR_SURFACE = 1, INSTANCER_DISTR_POISSON = 2, INSTANCER_DISTR_CSV_FILE = 3;
static const maxon::Int32 INSTANCER_DISTR_PARTICLE = 4, INSTANCER_DISTR_UV = 5, INSTANCER_DISP_TYPE_OBJECT = 4;

/// Octane's volume object (ID_VOLUMEOBJECT, volumeobject.h, an enum from 10000): its type (VOLOBJ_TYPE: 1 generator, the
/// "fog volume"; 2 VDB loader; 3 SDF), the generator's size (VOLUMEOBJECT_SIZE, document units, centred on the object), voxel size
/// (document units) and render multiplier, edge feather (0..1), sampler (0 legacy, 1 0..1 of the box, the default, 2 -1..1) and its
/// gamma, its texture; the VDB's file and sequence (offset, start, end, digits, loop), import unit (1 mm .. 12 miles, 4 metres by
/// default), the grids each channel is mapped from (1 density, 2 fuel, 3 heat, 4 burn, 5 temperature, 6 to 8 vel.x, y, z) with a scale
/// each, velocity motion blur; the medium (a Volume Medium, Absorption, Scattering or Standard Volume shader).
static const maxon::Int32 OCTANE_VOLUME_OBJECT = 1035792;
static const maxon::Int32 VOLOBJ_SIZE = 10000, VOLOBJ_VOXEL_SIZE = 10001, VOLOBJ_TEXTURE = 10002, VOLOBJ_VDB_FILE = 10003;
static const maxon::Int32 VOLOBJ_EDGE_FEATHER = 10010, VOLOBJ_VDB_UNIT = 10011, VOLOBJ_VDB_OFFSET = 10012, VOLOBJ_VDB_START = 10013;
static const maxon::Int32 VOLOBJ_VDB_END = 10014, VOLOBJ_VDB_DIGITS = 10015, VOLOBJ_ABSORPTION_MAP = 10017, VOLOBJ_SCATTER_MAP = 10018;
static const maxon::Int32 VOLOBJ_EMISSION_MAP = 10019, VOLOBJ_ABSORPTION_SCALE = 10020, VOLOBJ_SCATTER_SCALE = 10021, VOLOBJ_EMISSION_SCALE = 10022;
static const maxon::Int32 VOLOBJ_MEDIUM = 10024, VOLOBJ_MOTION_BLUR = 10026, VOLOBJ_TYPE = 10031, VOLOBJ_VDB_LOOP = 10032;
static const maxon::Int32 VOLOBJ_VOXEL_MULTIPLIER = 10033, VOLOBJ_SAMPLE_COORD = 10044, VOLOBJ_VOXEL_GAMMA = 10045;
static const maxon::Int32 VOLOBJ_TYPE_GENERATOR = 1, VOLOBJ_TYPE_VDB = 2, VOLOBJ_TYPE_SDF = 3;
static const maxon::Int32 VOLOBJ_SAMPLE_COORD_LEGACY = 0, VOLOBJ_SAMPLE_COORD_01 = 1, VOLOBJ_SAMPLE_COORD_NEGPOS = 2;
static const maxon::Int32 VOLOBJ_VDB_UNIT_METER = 4;

/// The media a volume object takes (c4d_symbols.h): Volume Medium (ID_OCTANE_VOLUME_MEDIUM), Volume Gradient (ID_OCTANE_VOLUME_RAMP),
/// Absorption and Scattering media, Standard Volume. The Volume Medium's parameters (VolumeMedium.h; types and defaults dumped):
/// density (2322, 100 by default; 2339 its hidden link), "Volume step %" (2329) and the shadow ray's step, the absorption colour
/// (2337, a vector; 2320 its link), its ramp (2321), "Invert absorption" (2323, on), the scattering colour (2338; 2324 its link), its
/// ramp (2325), the phase (2326, -1..1), the emission (2327: a Texture or Blackbody Emission) and its ramp (2328), "Single scatter
/// amount" (2333), "Ray step increase factor" (2336), "Volume padding" (2334). The Volume Gradient: its gradient (1131), interpolation
/// (1138: 0 constant, 1 linear, 2 smooth step, 3 Hermite), colour space (1141) and maximum value (1139).
static const maxon::Int32 OCTANE_VOLUME_MEDIUM = 1036940, OCTANE_VOLUME_GRADIENT = 1036942, OCTANE_STANDARD_VOLUME = 1058798;
static const maxon::Int32 OCTANE_ABSORPTION_MEDIUM = 1029510, OCTANE_SCATTERING_MEDIUM = 1029509, OCTANE_RANDOM_WALK_MEDIUM = 1054109;
static const maxon::Int32 VOLMED_DENSITY = 2322, VOLMED_DENSITY_LINK = 2339, VOLMED_STEP = 2329, VOLMED_ABSORPTION = 2337;
static const maxon::Int32 VOLMED_ABSORPTION_LINK = 2320, VOLMED_ABSORPTION_RAMP = 2321, VOLMED_INVERT = 2323, VOLMED_SCATTERING = 2338;
static const maxon::Int32 VOLMED_SCATTERING_LINK = 2324, VOLMED_SCATTERING_RAMP = 2325, VOLMED_PHASE = 2326, VOLMED_PHASE_LINK = 2347;
static const maxon::Int32 VOLMED_EMISSION = 2327, VOLMED_EMISSION_RAMP = 2328, VOLMED_SINGLE_SCATTER = 2333, VOLMED_PADDING = 2334;
static const maxon::Int32 VOLMED_STEP_INCREASE = 2336;
static const maxon::Int32 VOLGRAD_GRADIENT = 1131, VOLGRAD_INTERPOLATION = 1138, VOLGRAD_MAX = 1139, VOLGRAD_SPACE = 1141;

// --- The media of a surface and displacement (0.4.0) ------------------------------------------------------------------
// Their descriptions are made at run time (dumped); the ids are the enums of the description files named.

/// Absorption medium (AbsorptionMedium.h): ABSORPTION_ABS (2000, the colour's link), _DENSITY (100), _INVERT (on), _ABS_VALUE (the
/// colour, 0.5), _DENSITY_LINK. Its step lengths change nothing inside a surface (measured) and are not read.
static const maxon::Int32 ABSORPTION_LINK = 2000, ABSORPTION_DENSITY = 2001, ABSORPTION_INVERT = 2003, ABSORPTION_COLOR = 2011;
static const maxon::Int32 ABSORPTION_DENSITY_LINK = 2012;
/// Scattering medium (ScatteringMedium.h): SCATTERINGMEDIUM_ABSORPTION and _SCATTERING (2020, 2021: the colours' links), _PHASE, _EMISSION
/// (a link: Texture or Blackbody Emission), _DENSITY (100), _ABS_INVERT (on), _SINGLE_SCATTER_AMOUNT (1), _ABSORPTION_VALUE (0.5),
/// _SCATTERING_VALUE (black), _DENSITY_LINK, _PHASE_LINK.
static const maxon::Int32 SCATTERING_ABSORPTION_LINK = 2020, SCATTERING_COLOR_LINK = 2021, SCATTERING_PHASE = 2022, SCATTERING_EMISSION = 2023;
static const maxon::Int32 SCATTERING_DENSITY = 2024, SCATTERING_INVERT = 2026, SCATTERING_SINGLE_SCATTER = 2031, SCATTERING_ABSORPTION = 2035;
static const maxon::Int32 SCATTERING_COLOR = 2036, SCATTERING_DENSITY_LINK = 2037, SCATTERING_PHASE_LINK = 2045;
/// Random Walk medium (RandomWalkMedium.h): RANDWALKMED_DENSITY (100), _ALBEDO_LINK, _ALBEDO_VALUE (0.5), _RADIUS_LINK, _RADIUS_VALUE (a
/// float, 1), _BIAS (0.5), _DENSITY_LINK, _BIAS_LINK.
static const maxon::Int32 RANDOMWALK_DENSITY = 2350, RANDOMWALK_ALBEDO_LINK = 2351, RANDOMWALK_ALBEDO = 2352, RANDOMWALK_RADIUS_LINK = 2353;
static const maxon::Int32 RANDOMWALK_RADIUS = 2354, RANDOMWALK_BIAS = 2355, RANDOMWALK_DENSITY_LINK = 2364, RANDOMWALK_BIAS_LINK = 2371;

/// Displacement (ID_OCTANE_DISPLACEMENT 1031901, OctaneDisplacement.h): DISPLACEMENT_TYPE (0 texture, the default; 1 vertex), _TEXTURE (the
/// height map's link), _LEVELOFDETAIL (8..14: 256 to 16384 texels; 10 by default), _AMOUNT ("Height", 10 by default), _SHIFT, _MID ("Mid
/// level", 0), _DIRECTION (1 vertex normal, the default; 2 geometric normal; 3 smoothed normal), _FILTER_TYPE (0 none, 1 box, 2 Gaussian)
/// and _FILTER_RADIUS, _MAP_TYPE (vertex displacement: 0 vector, 1 height), _VECTOR_SPACE (0 object, 1 tangent), _SUBD_LEVEL (vertex
/// displacement's subdivision), _INPUT_AXES, _QUALITY, _CLAMP ("Clamp edge displacement").
static const maxon::Int32 OCTANE_DISPLACEMENT = 1031901, OCTANE_DISPLACEMENT_MIXER = 1053031;
static const maxon::Int32 DISPLACEMENT_TYPE = 2049, DISPLACEMENT_TEXTURE = 2050, DISPLACEMENT_LOD = 2051, DISPLACEMENT_AMOUNT = 2052;
static const maxon::Int32 DISPLACEMENT_SHIFT = 2053, DISPLACEMENT_MID = 2054, DISPLACEMENT_DIRECTION = 2055, DISPLACEMENT_FILTER_TYPE = 2057;
static const maxon::Int32 DISPLACEMENT_FILTER_RADIUS = 2058, DISPLACEMENT_MAP_TYPE = 2059, DISPLACEMENT_VECTOR_SPACE = 2060;
static const maxon::Int32 DISPLACEMENT_SUBD_LEVEL = 2062, DISPLACEMENT_INPUT_AXES = 2063, DISPLACEMENT_CLAMP = 2067;
static const maxon::Int32 DISPLACEMENT_TYPE_TEXTURE = 0, DISPLACEMENT_TYPE_VERTEX = 1;

// --- What else an Octane scene has (0.4.0: scene/octane_notes.h; the Camera tag's Imager and thin lens and the Object tag's camera
// and shadow visibility are translated: scene/octane_camera.h, the walk; the Object tag's general visibility, instance ID and light
// pass mask since 0.5.0: scene/octane_object.h) -------------------------------------------------------------------------------
// What registers in Cinema 4D 2027 with Octane 2027.1-2.0.5 (listed in c4dpy): 18 objects, 6 tags, one
// video post (the renderer) and one scene hook (1030798, Octane's own bookkeeping). Defaults and types are the run-time descriptions
// of a new tag or object, dumped there; the parameter ids are the enums of the description files named.

/// The Camera tag (ID_OCTANE_CAMERATAG, OctaneCameraexp.h, an enum from 1410): OCT_CAMERA_TYPE_SELECT (0 Thinlens, the default,
/// 1 Panoramic, 2 Baking, 3 OSL, 4 OSL baking, 5 Universal, 6 Realistic lens), OCT_CAMERA_ORTHOGRAPHIC, OCT_CAMERA_DISTORTION (0),
/// OCTANECAMERA_LENSSHIFT ((0, 0, 0)); the thin lens's depth of field: OCTANECAMERA_APERTURE (0: none), OCTANECAMERA_AUTOFOCUS (on),
/// OCTANECAMERA_FOCALDEPTH, OCT_CAMERA_BOKEH_SIDE_CNT (6), _ROT, _ROUNDNESS; OCT_CAMERA_STEREOOUT (0 disabled); motion blur
/// OCT_CAMERA_MOBLUR (off); post processing CAM_POSTENABLED (off). The Imager: OCTANECAMERA_ENABLE_IMAGER (off; off, none of its
/// values counts: measured), OCTANECAMERA_EXPOSURE (1, a factor), _GAMMA (1), _RESPONSE (5401 sRGB; 5400 Linear, 5402 Gamma 1.8,
/// 5403 Gamma 2.2, 5099 and on film responses), _VIGNETTING (0), _SATURATION (1), _WHITEBALANCE ("White point", (1, 1, 1)),
/// _HCOMPRESSION (0), _SATURATETOWHITE ("Clip to white", 0), _NAT_RESPONSE (off), OCT_CAMERA_IMAGER_CUSTOM_LUT (a file name) and
/// OCT_CAMERA_CUSTOMLUT_PRESETS (0 none), OCT_CAM_OCIO_OVERRIDE (off), OCT_CAMIMAGER_ACES_TONEMAP (off), OCT_CAMIMAGER_EN_DENOISER
/// (off), OCT_CAMIMAGER_UPSAMPLER_TYPE (0 none).
static const maxon::Int32 OCTANE_CAMERA_TAG = 1029524;
static const maxon::Int32 OCTCAM_TYPE = 1439, OCTCAM_ORTHOGRAPHIC = 1445, OCTCAM_DISTORTION = 1443, OCTCAM_LENS_SHIFT = 1450;
static const maxon::Int32 OCTCAM_APERTURE = 1412, OCTCAM_STEREO_OUTPUT = 1530, OCTCAM_MOTION_BLUR = 1448, OCTCAM_POST = 1520;
static const maxon::Int32 OCTCAM_IMAGER = 1423, OCTCAM_EXPOSURE = 1424, OCTCAM_GAMMA = 1427, OCTCAM_RESPONSE = 1428, OCTCAM_VIGNETTING = 1429;
static const maxon::Int32 OCTCAM_SATURATION = 1430, OCTCAM_WHITE_POINT = 1436, OCTCAM_HIGHLIGHT_COMPRESSION = 1454, OCTCAM_CLIP_TO_WHITE = 1435;
static const maxon::Int32 OCTCAM_NEUTRAL_RESPONSE = 1469, OCTCAM_CUSTOM_LUT = 1478, OCTCAM_LUT_PRESET = 1489, OCTCAM_OCIO_OVERRIDE = 1588;
static const maxon::Int32 OCTCAM_ACES_TONEMAP = 1558, OCTCAM_DENOISER = 1482, OCTCAM_UPSAMPLER = 1586;
static const maxon::Int32 OCTCAM_RESPONSE_SRGB = 5401, OCTCAM_TYPE_THINLENS = 0;
/// The thin lens's depth of field, translated (0.4.0: scene/octane_camera.h): OCTANECAMERA_FOCALDEPTH (a length, the focus while
/// auto focus is off or finds nothing), OCTANECAMERA_AUTOFOCUS (on), OCT_CAMERA_APERTUREEDGE (1, 0 to 3), OCT_CAMERA_BOKEH_SIDE_CNT (6),
/// _ROT (0 to 1: turns), _ROUNDNESS (1: round), OCTANECAMERA_APERTURE_ASPECTRATIO (1), OCTANECAMERA_FSTOP (the f-number, what renders;
/// Octane keeps the aperture, a radius in centimetres, in step with it: written, the aperture is turned into an f-number with the tag's
/// hidden OCTANECAMERA_FOCALLENGTH (1542, 35), evaluated, into the camera's focal length over twice the f-number; measured).
static const maxon::Int32 OCTCAM_FOCAL_DEPTH = 1418, OCTCAM_AUTO_FOCUS = 1419, OCTCAM_APERTURE_EDGE = 1444, OCTCAM_BOKEH_SIDES = 1474;
static const maxon::Int32 OCTCAM_BOKEH_ROTATION = 1475, OCTCAM_BOKEH_ROUNDNESS = 1476, OCTCAM_APERTURE_ASPECT = 1459, OCTCAM_FSTOP = 1457;
/// The Universal camera (camera type 5; 0.5.0, its depth of field translated in its mode Thinlens): OCT_UNICAM_MODE ("Camera mode" 1492:
/// 1 Thinlens, the default, 2 Orthographic, 3 Fisheye, 4 Equirectangular, 5 Cubemap), the depth of field of the thin lens's ids (aperture,
/// auto focus, focal depth, aspect, edge, blade count, rotation, roundedness) and its own: OCT_UNICAM_APERTURE_SHAPE (1515: 1 Circular, the
/// default, round whatever the blades; 2 Polygonal, the blades as the thin lens's bokeh; 3 Notched; 4 Custom, a texture
/// OCT_UNICAM_APERTURE_TEXTURE 1507), OCT_UNICAM_CENT_OBSTRUCTION (1512, 0), the notch's position and scale (1513, 1514), the optical
/// vignetting's distance and scale (1544, 0; 1545, 1), the split-focus diopter (1546, off), the aberrations (spherical 1502, coma 1503,
/// astigmatism 1504, field curvature 1505, all 0) and the distortion (texture switch 1497, spherical 1499, barrel 1500, its corners 1501).
/// The run-time description dumped with the type set to 5.
static const maxon::Int32 OCTCAM_TYPE_UNIVERSAL = 5, OCTCAM_UNIVERSAL_MODE = 1492, OCTCAM_UNIVERSAL_THINLENS = 1, OCTCAM_APERTURE_SHAPE = 1515;
static const maxon::Int32 OCTCAM_SHAPE_CIRCULAR = 1, OCTCAM_SHAPE_POLYGONAL = 2, OCTCAM_SHAPE_NOTCHED = 3, OCTCAM_SHAPE_CUSTOM = 4;
static const maxon::Int32 OCTCAM_OBSTRUCTION = 1512, OCTCAM_OPTICAL_VIGNETTING = 1544, OCTCAM_OPTICAL_VIGNETTING_SCALE = 1545, OCTCAM_SPLIT_FOCUS = 1546;
static const maxon::Int32 OCTCAM_ABERRATION_FIRST = 1502, OCTCAM_ABERRATION_LAST = 1505, OCTCAM_DISTORTION_TEXTURE = 1497;
static const maxon::Int32 OCTCAM_SPHERICAL_DISTORTION = 1499, OCTCAM_BARREL = 1500, OCTCAM_BARREL_CORNERS = 1501;
/// The post processing, under CAM_POSTENABLED (OCTCAM_POST; 0.4.0: scene/octane_camera.h, ReadOctanePost), the enum of
/// OctaneCameraexp.h from 1520, defaults of a new tag dumped: CAM_BOOMPOWER ("Bloom power", 1,
/// 0.001 to 100000), CAM_GLAREPOWER (0.1), CAM_GLARE_RAY_AMOUNT (3), CAM_GLARE_ANGLE (15, degrees, -90 to 90), CAM_GLARE_BLUR (0.001,
/// 0.001 to 0.2), CAM_SPECTRAL_INT (0, 0 to 1), CAM_SPECTRAL_SHIFT (2, 0 to 6), CAM_POST_CUTOFF (0), CAM_POST_SPREAD_START (0.0001,
/// 0.00005 to 0.001) and _END (1, 0.001 to 1), CAM_POST_SCALE_WITH_FILM (on), the group "Lens effects": CAM_POST_CHROMA_AB_INTENS
/// ("Chromatic aberration intensity", 0, 0 to 1), CAM_POST_LENSFLARE_INTENS (0) and _EXTENT (2); the group "Volume effects":
/// CAM_POST_LIGHT_BEAMS (off), CAM_POST_FOG (off). OCT_CAM_REALISTIC_CHROMATIC_ABERRATION is the Realistic lens camera type's own.
static const maxon::Int32 OCTCAM_BLOOM = 1521, OCTCAM_GLARE = 1522, OCTCAM_GLARE_RAYS = 1523, OCTCAM_GLARE_ANGLE = 1524, OCTCAM_GLARE_BLUR = 1525;
static const maxon::Int32 OCTCAM_SPECTRAL_INTENSITY = 1526, OCTCAM_SPECTRAL_SHIFT = 1527, OCTCAM_POST_CUTOFF = 1539, OCTCAM_SPREAD_START = 1564;
static const maxon::Int32 OCTCAM_SPREAD_END = 1565, OCTCAM_CHROMATIC_ABERRATION = 1566, OCTCAM_LENS_FLARE = 1567, OCTCAM_LENS_FLARE_EXTENT = 1568;
static const maxon::Int32 OCTCAM_LIGHT_BEAMS = 1569, OCTCAM_POST_FOG = 1570, OCTCAM_SCALE_WITH_FILM = 1581, OCTCAM_REALISTIC_CHROMATIC_ABERRATION = 1584;

/// The Object tag (ID_OCTANE_OBJECTTAG, OctaneObjectTag.h): OBJECTTAG_VISIBILITY ("General visibility", 1), _CAM_VISIBILITY (on),
/// _SHADOW_VISIBILITY (on), _DIRT_VIS, _ROUNDEDGE_VIS, _CURVATURE_VIS (on), _INSTANCE_ID (0, at least -1), _LAYERID (1), _BAKEID (1),
/// _OBJECT_MOBLUR ("Enable motion data": 0 Disabled, 1 Transform, the default, 2 Transform/vertex, 3 Vertex speed), _SUBDIV_LEVEL (0),
/// _RENDER_AS_HAIR (off), OBJTAG_PARTICLE_ENABLE (0 none), OBJTAG_MESHLET_ENABLE (off), OBJECTTAG_USE_LGHT_MASK (1327 enabled, the
/// default; 1328 disabled) with the light pass switches _LIGHTID_S (sun), _E (environment), _1 to _8 (1331 to 1338) and _9 to _20
/// (1345 to 1356), all on. Camera and shadow visibility, general visibility, the instance ID and the light pass mask are translated
/// (0.4.0 and 0.5.0: scene/octane_object.h).
static const maxon::Int32 OCTANE_OBJECT_TAG = 1029603;
static const maxon::Int32 OBJTAG_VISIBILITY = 1282, OBJTAG_CAMERA_VISIBILITY = 1283, OBJTAG_SHADOW_VISIBILITY = 1284, OBJTAG_DIRT_VISIBILITY = 1339;
static const maxon::Int32 OBJTAG_ROUNDEDGE_VISIBILITY = 1502, OBJTAG_CURVATURE_VISIBILITY = 1343, OBJTAG_LAYER_ID = 1288, OBJTAG_BAKE_ID = 1310;
static const maxon::Int32 OBJTAG_MOTION_BLUR = 1285, OBJTAG_SUBDIVISION = 1291, OBJTAG_RENDER_AS_HAIR = 1303, OBJTAG_PARTICLES = 1295;
static const maxon::Int32 OBJTAG_MESHLET = 1508, OBJTAG_LIGHT_MASK = 1326, OBJTAG_LIGHT_MASK_ENABLED = 1327;
static const maxon::Int32 OBJTAG_LIGHT_SUN = 1329, OBJTAG_LIGHT_ENVIRONMENT = 1330, OBJTAG_LIGHT_1 = 1331, OBJTAG_LIGHT_9 = 1345;
static const maxon::Int32 OBJTAG_MOTION_BLUR_TRANSFORM = 1, OBJTAG_INSTANCE_ID = 1324;
/// The light pass IDs the mask has switches for (1 to 20; OCTANE_LIGHT_TAG's LIGHTTAG_PASS_ID).
static const maxon::Int32 OBJTAG_LIGHT_PASSES = 20;

/// The Instance Range texture (ID_INSTANCE_RANGE_TEXTURE, InstanceRange.h): INST_RANGE_MAX_ID (0), INST_RANGE_INVERT (off). The
/// Instance Highlight texture (ID_OCTANE_INSTANCE_HIGHLIGHT, InstanceHighlight.h; its description is made at run time and was dumped):
/// the highlight colour (1200, white) and its link, the regular colour (1202, black) and its link, the instance ID (1204, a float, 0),
/// "Swap colors" (1205, off). Both read the Object tag's instance ID (0.5.0: materials/octane_nodes.cpp).
static const maxon::Int32 OCTANE_INSTANCE_RANGE = 1039376, INSTANCE_RANGE_MAX = 1160, INSTANCE_RANGE_INVERT = 1161;
static const maxon::Int32 OCTANE_INSTANCE_HIGHLIGHT = 1060155, HIGHLIGHT_COLOR = 1200, HIGHLIGHT_COLOR_LINK = 1201, HIGHLIGHT_REGULAR = 1202;
static const maxon::Int32 HIGHLIGHT_REGULAR_LINK = 1203, HIGHLIGHT_ID = 1204, HIGHLIGHT_SWAP = 1205;

/// The Rest Position tag (ID_OCTANE_REST_POSITION_TAG, OctaneRestPositionTag.h): REST_POSITION_TAG_ENABLED (on).
static const maxon::Int32 OCTANE_REST_POSITION_TAG = 1065101, RESTPOSITION_ENABLED = 1001;

/// Objects of Octane's that Octane makes at render time and Cinema 4D has no cache of (measured at their defaults: none has one):
/// Vectron (ID_OCTANE_VECTRON), the Vectron Op, displacement, Domain transform, Circular and Linear array, Avoid, Mirror, Pull,
/// Push, Repel and Bake SDF to mesh (the "Vectron family": operators that sit below a Vectron), the ORBX Loader (OrbxLoader.h),
/// Decal (OctaneDecal.h, a dynamic node 477), Gaussian Splat (OctaneGaussianSplat.h, a dynamic node 481) and Unit Volume
/// (OctaneUnitVolume.h, a dynamic node 295). Meshlet (1065726) and the OSL object do not register in 2027.
static const maxon::Int32 OCTANE_VECTRON = 1050417, OCTANE_VECTRON_OP = 1059119, OCTANE_ORBX_LOADER = 1050418, OCTANE_DECAL = 1065204;
static const maxon::Int32 OCTANE_GAUSSIAN_SPLAT = 1065727, OCTANE_UNIT_VOLUME = 1073439;
static const maxon::Int32 OCTANE_VECTRON_FAMILY[] = { 1050417, 1059119, 1065206, 1065207, 1065729, 1065730, 1065731, 1065732, 1065733, 1065734,
	1065735, 1070648 };

/// The Gaussian Splat object (OctaneGaussianSplat.h; 0.4.0: scene/octane_splat.h). Its own parameters: the file (GAUSSIANSPLAT_FILE,
/// a .ply or .spz), the coordinate conversion (0 none, 1 "Rotate X 180", 2 "Rotate Z 180", the default), the numbered file sequence
/// ("Enable Animation" 3003, off; "Start Frame" 3004 and "End Frame" 3005, 0 and 100 in a new object and set to the numbers of the
/// files there are when a file is chosen; "Playback" 3006: 0 single, 1 loop, the default, 2 ping-pong; "Offset" 3007;
/// measured against Octane's render: the file shown at frame f has the number f + offset in place of the digits in the named
/// file's name, held at start and end with "single", wrapped into start..end with "loop", and with "ping-pong" forwards and
/// backwards with each end shown twice; a file that is missing shows nothing), and a viewport group (3008 to 3016, SH
/// level 3011: the view only). Its render settings are the pins of its dynamic node (OCTANE_NODE_PIN_VALUES; read in
/// c4dpy): tint colour ((1, 1, 1)), alpha min (0.01), covariance bias (0) and scale (1), intensity (1), colour
/// space (1), shadow strength (0), shadow ray offset (0), lighting mode (0), light pass id (1), clipping mode (0). A texture linked
/// into the tint lies in OCTANE_NODE_PIN_LINKS.
static const maxon::Int32 OCTSPLAT_FILE = 3024, OCTSPLAT_CONVERSION = 3025, OCTSPLAT_ANIMATION = 3003;
static const maxon::Int32 OCTSPLAT_ANIM_START = 3004, OCTSPLAT_ANIM_END = 3005, OCTSPLAT_ANIM_PLAYBACK = 3006, OCTSPLAT_ANIM_OFFSET = 3007;
static const maxon::Int32 OCTSPLAT_PLAYBACK_SINGLE = 0, OCTSPLAT_PLAYBACK_LOOP = 1, OCTSPLAT_PLAYBACK_PINGPONG = 2;
static const maxon::Int32 OCTSPLAT_CONVERSION_NONE = 0, OCTSPLAT_CONVERSION_ROTATE_X_180 = 1, OCTSPLAT_CONVERSION_ROTATE_Z_180 = 2;
static const maxon::Int32 OCTSPLAT_P_TINT = 10853, OCTSPLAT_P_ALPHA_MIN = 12632, OCTSPLAT_P_COVARIANCE_BIAS = 12666, OCTSPLAT_P_COVARIANCE_SCALE = 12667;
static const maxon::Int32 OCTSPLAT_P_INTENSITY = 10807, OCTSPLAT_P_COLOR_SPACE = 10616, OCTSPLAT_P_SHADOW_STRENGTH = 12663, OCTSPLAT_P_LIGHTING_MODE = 12664;
static const maxon::Int32 OCTSPLAT_P_CLIPPING_MODE = 12695;

/// The render settings (vprenderer.h): VP_KERNEL_ENABLE (1005, "Override render settings (kernel, imager, post) for final renders":
/// off, the kernel type does not count; measured: the info channel kernel renders as path tracing then), SET_KERNEL_TYPE (3001: 0 info
/// channel, 1 direct light, 2 path tracing, 3 PMC, 4 photon tracing), VP_CLAY_SELECTION (1016, "Clay Rendering": 0 off),
/// SET_PASSES_ENABLED (3280, the render passes), SET_AOV_GROUP_IN_CNT (1800, the AOV groups: 0, one per press of "Add group"),
/// SET_RENDERAOV_IN_CNT (3700, the render AOVs: 0), and the render layer's "Enable" (3400; its layer id 3401). The video post's own
/// SET_CAMIMAGER_* (3041 exposure ...) are in its container but in no description, and the final render does not follow them
/// (measured: an exposure of 2 written there changes nothing, with and without a Camera tag): not named.
static const maxon::Int32 OCTANE_KERNEL_OVERRIDE = 1005, OCTANE_KERNEL_INFO = 0, OCTANE_CLAY = 1016, OCTANE_PASSES = 3280;
static const maxon::Int32 OCTANE_AOV_GROUPS = 1800, OCTANE_RENDER_AOVS = 3700, OCTANE_RENDER_LAYERS = 3400;

} // namespace cyclesrender

#endif // CYCLESRENDER_OCTANE_IDS_H__
