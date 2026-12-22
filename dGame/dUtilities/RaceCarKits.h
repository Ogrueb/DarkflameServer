#pragma once

#include <string>
#include <vector>

/**
 * The stock race cars of the client. Each is an item pack that holds the parts of the car, such as the Burst Tamale Package.
 */
namespace RaceCarKits {
	/**
	 * Finds the item packs that make up a whole race car
	 * @param exampleParts The assemblyPartLOTs of a working car, which show what parts a car needs and in what order.
	 *        Packs without a chassis or wheels get the ones of the example.
	 * @return The assemblyPartLOTs of each stock car. Empty if the example isn't a proper car.
	 */
	std::vector<std::u16string> Find(const std::u16string& exampleParts);
}
