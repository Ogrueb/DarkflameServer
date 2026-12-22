#include "RaceCarKits.h"

#include <algorithm>
#include <cstdint>
#include <map>
#include <optional>
#include <string_view>

#include "CDClientDatabase.h"
#include "CDClientManager.h"
#include "CDComponentsRegistryTable.h"
#include "GeneralUtils.h"
#include "dCommonVars.h"
#include "eReplicaComponentType.h"

namespace {
	// The part codes of the client database for the parts that packs can leave out, as they fit every car
	constexpr int32_t g_chassisPartCode = 0;
	constexpr int32_t g_wheelsPartCode = 1;

	struct Part {
		LOT lot{};
		int32_t buildType{}; // What the part is for, such as a car or a rocket
		int32_t partCode{}; // Which part of the build it is
	};

	// The part in each spot of a car. A spot that a pack has several parts for is empty.
	using pack_t = std::map<int32_t, std::optional<LOT>>;

	std::optional<Part> FindPart(const LOT lot) {
		const auto moduleID = CDClientManager::GetTable<CDComponentsRegistryTable>()->GetByIDAndType(lot, eReplicaComponentType::MODULE);
		if (moduleID <= 0) return std::nullopt;

		auto query = CDClientDatabase::CreatePreppedStmt("SELECT buildType, partCode FROM ModuleComponent WHERE id = ?;");
		query.bind(1, moduleID);
		auto result = query.execQuery();
		if (result.eof() || result.fieldIsNull("buildType") || result.fieldIsNull("partCode")) return std::nullopt;
		return Part{ lot, result.getIntField("buildType"), result.getIntField("partCode") };
	}

	// Reads the parts of a car, which look like 1:8129;1:8130;
	std::vector<Part> ParseParts(const std::u16string& partsAsString) {
		std::vector<Part> parts;
		for (const auto& entry : GeneralUtils::SplitString(GeneralUtils::UTF16ToWTF8(partsAsString), ';')) {
			if (entry.empty()) continue;
			const auto separator = entry.find(':');
			if (separator == std::string::npos) return {};
			const auto lot = GeneralUtils::TryParse<LOT>(std::string_view(entry).substr(separator + 1));
			const auto part = lot ? FindPart(*lot) : std::nullopt;
			if (!part) return {};
			// All parts have to be for the same build, and each for another spot
			if (!parts.empty() && parts.front().buildType != part->buildType) return {};
			if (std::ranges::find(parts, part->partCode, &Part::partCode) != parts.end()) return {};
			parts.push_back(*part);
		}
		return parts;
	}

	// Finds the packs that hold parts for a type of build. What is in a pack is stored as its loot.
	std::map<int32_t, pack_t> FindPacks(const int32_t buildType) {
		auto query = CDClientDatabase::CreatePreppedStmt(
			"SELECT DISTINCT package.id AS packageID, module.partCode AS partCode, loot.itemid AS lot "
			"FROM ModuleComponent AS module "
			"JOIN ComponentsRegistry AS registry ON registry.component_type = ? AND registry.component_id = module.id "
			"JOIN LootTable AS loot ON loot.itemid = registry.id "
			"JOIN LootMatrix AS matrix ON matrix.LootTableIndex = loot.LootTableIndex "
			"JOIN PackageComponent AS package ON package.LootMatrixIndex = matrix.LootMatrixIndex "
			"WHERE module.buildType = ?;");
		query.bind(1, static_cast<int32_t>(eReplicaComponentType::MODULE));
		query.bind(2, buildType);

		std::map<int32_t, pack_t> packs;
		for (auto result = query.execQuery(); !result.eof(); result.nextRow()) {
			auto& pack = packs[result.getIntField("packageID")];
			const auto [entry, isNew] = pack.emplace(result.getIntField("partCode"), result.getIntField("lot"));
			if (!isNew) entry->second = std::nullopt;
		}
		return packs;
	}
}

std::vector<std::u16string> RaceCarKits::Find(const std::u16string& exampleParts) {
	const auto example = ParseParts(exampleParts);
	if (example.empty()) return {};

	std::vector<std::u16string> kits;
	for (const auto& [packageID, pack] : FindPacks(example.front().buildType)) {
		// Put the parts in the same order as the example
		std::u16string kit;
		bool isComplete = true;
		for (const auto& part : example) {
			auto lot = part.lot;
			const auto packPart = pack.find(part.partCode);
			if (packPart != pack.end() && packPart->second) {
				lot = *packPart->second;
			} else if (part.partCode != g_chassisPartCode && part.partCode != g_wheelsPartCode) {
				isComplete = false;
				break;
			}
			if (!kit.empty()) kit += u'+';
			kit += u"1:" + GeneralUtils::to_u16string(lot);
		}
		// Some packs hold the same car
		if (isComplete && std::ranges::find(kits, kit) == kits.end()) kits.push_back(kit);
	}
	return kits;
}
