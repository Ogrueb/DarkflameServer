#include "RaceCarKits.h"

#include <algorithm>
#include <cstdint>
#include <optional>
#include <string_view>
#include <utility>

#include "CDClientDatabase.h"
#include "CDClientManager.h"
#include "CDComponentsRegistryTable.h"
#include "CDItemSetsTable.h"
#include "GeneralUtils.h"
#include "dCommonVars.h"
#include "eReplicaComponentType.h"

namespace {
	// Every car has the same chassis, so a kit may leave it out
	constexpr LOT g_chassisLot = 8129;

	// The type of build a part is for, such as a car or a rocket, and which part of that build it is
	using partSlot_t = std::pair<int32_t, int32_t>;

	struct Part {
		LOT lot{};
		partSlot_t slot{};
	};

	std::optional<partSlot_t> FindSlot(const LOT lot) {
		const auto moduleID = CDClientManager::GetTable<CDComponentsRegistryTable>()->GetByIDAndType(lot, eReplicaComponentType::MODULE);
		if (moduleID <= 0) return std::nullopt;

		auto query = CDClientDatabase::CreatePreppedStmt("SELECT buildType, partCode FROM ModuleComponent WHERE id = ?;");
		query.bind(1, moduleID);
		auto result = query.execQuery();
		if (result.eof() || result.fieldIsNull("buildType") || result.fieldIsNull("partCode")) return std::nullopt;
		return partSlot_t{ result.getIntField("buildType"), result.getIntField("partCode") };
	}

	// Adds a part to a car, unless it isn't a part or the car already has one in that slot
	bool AddPart(std::vector<Part>& parts, std::string_view lotAsString) {
		const auto start = lotAsString.find_first_not_of(' ');
		if (start == std::string_view::npos) return false;
		lotAsString = lotAsString.substr(start, lotAsString.find_last_not_of(' ') - start + 1);

		const auto lot = GeneralUtils::TryParse<LOT>(lotAsString);
		if (!lot) return false;
		const auto slot = FindSlot(*lot);
		if (!slot || std::ranges::find(parts, *slot, &Part::slot) != parts.end()) return false;
		parts.push_back({ *lot, *slot });
		return true;
	}
}

std::vector<std::u16string> RaceCarKits::Find(const std::u16string& exampleParts) {
	// Looks like 1:8129;1:8130;
	std::vector<Part> example;
	for (const auto& entry : GeneralUtils::SplitString(GeneralUtils::UTF16ToWTF8(exampleParts), ';')) {
		if (entry.empty()) continue;
		const auto separator = entry.find(':');
		if (separator == std::string::npos || !AddPart(example, std::string_view(entry).substr(separator + 1))) return {};
	}
	if (example.empty()) return {};

	std::vector<std::u16string> kits;
	for (const auto& set : CDClientManager::GetTable<CDItemSetsTable>()->Query([](const CDItemSets&) { return true; })) {
		std::vector<Part> parts;
		const auto items = GeneralUtils::SplitString(set.itemIDs, ',');
		if (!std::ranges::all_of(items, [&parts](const std::string& item) { return item.empty() || AddPart(parts, item); })) continue;

		// Put the parts in the same order as the example
		std::u16string kit;
		size_t used = 0;
		bool isComplete = true;
		for (const auto& [exampleLot, slot] : example) {
			const auto part = std::ranges::find(parts, slot, &Part::slot);
			if (part == parts.end() && exampleLot != g_chassisLot) {
				isComplete = false;
				break;
			}
			if (part != parts.end()) used++;
			if (!kit.empty()) kit += u'+';
			kit += u"1:" + GeneralUtils::to_u16string(part != parts.end() ? part->lot : exampleLot);
		}
		// A kit with parts that the example has no slot for isn't a car. Neither is one without any parts.
		if (!isComplete || used == 0 || used != parts.size()) continue;
		if (std::ranges::find(kits, kit) == kits.end()) kits.push_back(kit);
	}
	return kits;
}
