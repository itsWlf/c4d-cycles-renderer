// SPDX-License-Identifier: Apache-2.0
// OctaneRender's Scatter object (0.4.0): its copies as its MoGraph data holds them, and which of its children each shows. The
// exporter's walk instances the children on them (SceneExporter::WalkOctaneScatter, in octane_scatter.cpp) as it does a Cycles
// Scatter's sources. What each rule rests on was measured against Octane's render (docs/reference/c4d-sdk.md, "Octane", "The
// Scatter").

#ifndef CYCLESRENDER_OCTANE_SCATTER_H__
#define CYCLESRENDER_OCTANE_SCATTER_H__

#include "c4d.h"
#include "maxon/basearray.h"

namespace cyclesrender
{

/// Whether @p op is OctaneRender's Scatter object (OCTANE_SCATTER_OBJECT, scene/octane_ids.h).
maxon::Bool IsOctaneScatter(const cinema::BaseObject* op);

/// The copies of an Octane Scatter, by the child each shows (the same order as the children given to ReadOctaneScatterCopies).
struct OctaneScatterCopies
{
	maxon::BaseArray<maxon::BaseArray<cinema::Matrix>> matrices;   ///< per child: the global matrix of each copy that shows it
	maxon::BaseArray<maxon::BaseArray<maxon::Color64>> colors;     ///< per child: MoGraph's colour of each of those copies, as stored
	maxon::BaseArray<maxon::BaseArray<maxon::Int32>> indices;      ///< per child: each copy's index in the MoGraph data
	maxon::BaseArray<maxon::String> notes;                         ///< what the data does not carry, for the console (without the name)
	maxon::Int count = 0;                                          ///< copies in all
};

//----------------------------------------------------------------------------------------
/// Reads the copies of the Octane Scatter @p scatter from its MoGraph data (the tag ID_MOTAGDATA, which it carries for every
/// display type; measured), as Octane renders them:
///
/// - each copy that MoGraph's flags show, at its matrix taken as global: measured, Octane's render follows the data's matrices
///   as they are, with the Scatter, its parent or its surface moved (the Scatter's own matrix is not applied);
/// - the child it shows, of @p children (the Scatter's children, in order): the data does not say (MODATA_CLONE is 0 for every
///   copy with two and three children); Octane's own choice is only in the cache the Scatter builds for its display "Object", one
///   render instance per copy whose place is the Scatter's matrix times the copy's, and it agrees with the render (measured). The
///   copies are matched to those instances by place; without that cache the children take turns (named in @p copies' notes);
/// - its MoGraph colour as stored (the Scatter's own grey of 0.5, or an effector's), and its index, for what a material reads.
///
/// A Scatter switched off holds no data. A distribution its menu does not offer (Poisson, Particle, UV) is read as any other.
/// @param[in] scatter						The Scatter (not const: its tag is sent MSG_GET_MODATA). nullptr reads nothing.
/// @param[in] children						Its children in order; not owned.
/// @param[out] copies						Gets one entry per child in each of its arrays, empty where no copy shows the child.
//----------------------------------------------------------------------------------------
maxon::Result<void> ReadOctaneScatterCopies(cinema::BaseObject* scatter, const maxon::BaseArray<cinema::BaseObject*>& children, OctaneScatterCopies& copies);

} // namespace cyclesrender

#endif // CYCLESRENDER_OCTANE_SCATTER_H__
