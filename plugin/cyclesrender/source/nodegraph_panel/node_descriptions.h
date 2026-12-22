// SPDX-License-Identifier: Apache-2.0
// What Cinema 4D's description database says of the Cycles nodes beyond the node table (nodespace/cycles_nodes.h): the
// foldable sections, the sliders' ranges and when a setting shows. Read from the registered database at run time, so that
// the node graph panel and Cinema 4D's Node Editor show the same (both come from tools/make_nodes.py).

#ifndef CYCLESRENDER_NODE_DESCRIPTIONS_H__
#define CYCLESRENDER_NODE_DESCRIPTIONS_H__

#include "c4d.h"
#include "maxon/hashmap.h"

namespace cyclesrender
{

/// What the database says of a port.
struct PortDescription
{
	maxon::String id;							///< "in.roughness"
	maxon::String group;					///< the group it is in
	maxon::String show;						///< when it shows, as a condition on the settings; empty: always
	maxon::Bool slider = false;		///< a number with the range low to high
	maxon::Float low = 0.0;
	maxon::Float high = 1.0;
	maxon::Float step = 0.0;			///< 0: none given
};

/// A foldable group of ports.
struct GroupDescription
{
	maxon::String id;							///< "group.thin_film"
	maxon::Bool open = false;			///< open on a new node
};

/// A node's entry.
struct NodeDescription
{
	maxon::BaseArray<PortDescription> ports;
	maxon::BaseArray<GroupDescription> groups;

	/// The port called @p id, or nullptr.
	const PortDescription* FindPort(const maxon::String& id) const;
};

/// The entry of the node with this Cinema 4D id, read once; without any port when the database has none.
const NodeDescription& GetNodeDescription(const maxon::Char* asset);

/// Whether the condition @p show ('prop.a=="X" || (prop.b && !prop.c)') holds. @p values has a setting's value by its port's id: an option's
/// identifier, a switch as "1" or "0". A condition this cannot read counts as holding.
maxon::Bool IsConditionMet(const maxon::String& show, const maxon::HashMap<maxon::String, maxon::String>& values);

} // namespace cyclesrender

#endif // CYCLESRENDER_NODE_DESCRIPTIONS_H__
