#pragma once

#include <string>
#include <vector>

/**
 * The stock race cars of the client. The client database lists the parts of each as an item set.
 */
namespace RaceCarKits {
	/**
	 * Finds the item sets that make up a whole race car
	 * @param exampleParts The assemblyPartLOTs of a working car, which show what parts a car needs and in what order
	 * @return The assemblyPartLOTs of each stock car. Empty if the example isn't a proper car.
	 */
	std::vector<std::u16string> Find(const std::u16string& exampleParts);
}
