// SPDX-License-Identifier: Apache-2.0
// Cinema 4D's noises as look-alikes (noise_lookalike.h): the Blender texture of a look and the stretch of its values to the look's
// mean and spread.

#include "c4d.h"

#include "noise_lookalike.h"

namespace cyclesrender
{

maxon::Result<NodeOutput> NoiseLookValue(NodeGraph& graph, const NoiseLook& look, const NodeOutput& at, maxon::Float64 octaves, maxon::Float64 lacunarity,
	maxon::Float64 roughness, maxon::Bool raw)
{
	iferr_scope;
	NodeOutput base;
	switch (look.base)
	{
		case NOISE_BASE::FBM:
		{
			const maxon::Int noise = graph.Add("ShaderNodeTexNoise") iferr_return;
			graph.SetProperty(noise, "noise_dimensions", "3D"_s);
			graph.SetProperty(noise, "normalize", !(raw && look.octaves));
			graph.SetInput(noise, "Scale", 1.0);
			graph.SetInput(noise, "Detail", look.octaves ? maxon::Min(15.0, maxon::Max(1.0, octaves) - 1.0) : 0.0);
			graph.SetInput(noise, "Roughness", roughness);
			graph.SetInput(noise, "Lacunarity", lacunarity);
			graph.SetInput(noise, "Distortion", look.distortion);
			graph.Link(at, noise, "Vector") iferr_return;
			base = NodeOutput { noise, "Fac"_s };
			break;
		}
		case NOISE_BASE::PATCHES:
		{
			const maxon::Int noise = graph.Add("ShaderNodeTexNoise") iferr_return;
			graph.SetProperty(noise, "noise_dimensions", "3D"_s);
			graph.SetInput(noise, "Scale", 1.0);
			graph.SetInput(noise, "Detail", look.octaves ? maxon::Min(15.0, maxon::Max(1.0, octaves) - 1.0) : 0.0);
			graph.SetInput(noise, "Roughness", roughness);
			graph.SetInput(noise, "Lacunarity", lacunarity);
			graph.SetInput(noise, "Distortion", look.distortion);
			graph.Link(at, noise, "Vector") iferr_return;
			const maxon::Int half = graph.Add("ShaderNodeMath") iferr_return;
			graph.SetProperty(half, "operation", "SUBTRACT"_s);
			graph.Link(NodeOutput { noise, "Fac"_s }, half, "Value") iferr_return;
			graph.SetInput(half, "Value_001", 0.5);
			const maxon::Int floor = graph.Add("ShaderNodeMath") iferr_return;
			graph.SetProperty(floor, "operation", "MAXIMUM"_s);
			graph.Link(NodeOutput { half, "Value"_s }, floor, "Value") iferr_return;
			graph.SetInput(floor, "Value_001", 0.0);
			base = NodeOutput { floor, "Value"_s };
			break;
		}
		case NOISE_BASE::SQUARED:
		case NOISE_BASE::RIDGE:
		{
			// Blender's Ridged Multifractal at gain 0 is its first octave alone: (offset - |n|)^2, n Blender's signed noise.
			const maxon::Int noise = graph.Add("ShaderNodeTexNoise") iferr_return;
			graph.SetProperty(noise, "noise_dimensions", "3D"_s);
			graph.SetProperty(noise, "noise_type", "RIDGED_MULTIFRACTAL"_s);
			graph.SetInput(noise, "Scale", 1.0);
			graph.SetInput(noise, "Detail", 0.0);
			graph.SetInput(noise, "Offset", look.base == NOISE_BASE::RIDGE ? 1.0 : 0.0);
			graph.SetInput(noise, "Gain", 0.0);
			graph.SetInput(noise, "Distortion", look.distortion);
			graph.Link(at, noise, "Vector") iferr_return;
			base = NodeOutput { noise, "Fac"_s };
			if (look.base == NOISE_BASE::RIDGE)
			{
				const maxon::Int sharpen = graph.Add("ShaderNodeMath") iferr_return;
				graph.SetProperty(sharpen, "operation", "POWER"_s);
				graph.Link(base, sharpen, "Value") iferr_return;
				graph.SetInput(sharpen, "Value_001", 4.0);
				base = NodeOutput { sharpen, "Value"_s };
			}
			break;
		}
		case NOISE_BASE::VORONOI_F1:
		case NOISE_BASE::VORONOI_EDGE:
		case NOISE_BASE::VORONOI_CELLS:
		{
			NodeOutput where = at;
			if (look.distortion > 0.0)
			{
				// A displaced Voronoi: the coordinates moved by a noise of the same frequency.
				const maxon::Int shift = graph.Add("ShaderNodeTexNoise") iferr_return;
				graph.SetProperty(shift, "noise_dimensions", "3D"_s);
				graph.SetInput(shift, "Scale", 1.0);
				graph.SetInput(shift, "Detail", 2.0);
				graph.Link(at, shift, "Vector") iferr_return;
				const maxon::Int moved = graph.Add("ShaderNodeVectorMath") iferr_return;
				graph.SetProperty(moved, "operation", "MULTIPLY_ADD"_s);
				graph.Link(NodeOutput { shift, "Color"_s }, moved, "Vector") iferr_return;
				graph.SetInput(moved, "Vector_001", cinema::Vector(2.0 * look.distortion));
				graph.Link(at, moved, "Vector_002") iferr_return;
				where = NodeOutput { moved, "Vector"_s };
			}
			const maxon::Int voronoi = graph.Add("ShaderNodeTexVoronoi") iferr_return;
			graph.SetProperty(voronoi, "voronoi_dimensions", "3D"_s);
			graph.SetProperty(voronoi, "feature", look.base == NOISE_BASE::VORONOI_EDGE ? "DISTANCE_TO_EDGE"_s : "F1"_s);
			if (look.base == NOISE_BASE::VORONOI_EDGE)
				graph.SetProperty(voronoi, "normalize", true);
			graph.SetInput(voronoi, "Scale", 1.0);
			graph.SetInput(voronoi, "Randomness", 1.0);
			graph.Link(where, voronoi, "Vector") iferr_return;
			if (look.base == NOISE_BASE::VORONOI_CELLS)
			{
				const maxon::Int separate = graph.Add("ShaderNodeSeparateColor") iferr_return;
				graph.Link(NodeOutput { voronoi, "Color"_s }, separate, "Color") iferr_return;
				base = NodeOutput { separate, "Red"_s };
			}
			else
			{
				base = NodeOutput { voronoi, "Distance"_s };
			}
			break;
		}
		case NOISE_BASE::CELLS:
		{
			const maxon::Int floor = graph.Add("ShaderNodeVectorMath") iferr_return;
			graph.SetProperty(floor, "operation", "FLOOR"_s);
			graph.Link(at, floor, "Vector") iferr_return;
			const maxon::Int white = graph.Add("ShaderNodeTexWhiteNoise") iferr_return;
			graph.SetProperty(white, "noise_dimensions", "3D"_s);
			graph.Link(NodeOutput { floor, "Vector"_s }, white, "Vector") iferr_return;
			base = NodeOutput { white, "Value"_s };
			break;
		}
	}
	// The values moved to the look's mean and spread.
	const maxon::Float64 stretch = look.blenderSpread > 0.0 ? look.spread / look.blenderSpread : 1.0;
	const maxon::Int value = graph.Add("ShaderNodeMath") iferr_return;
	graph.SetProperty(value, "operation", "MULTIPLY_ADD"_s);
	graph.Link(base, value, "Value") iferr_return;
	graph.SetInput(value, "Value_001", stretch);
	graph.SetInput(value, "Value_002", look.mean - look.blenderMean * stretch);
	return NodeOutput { value, "Value"_s };
}

} // namespace cyclesrender
