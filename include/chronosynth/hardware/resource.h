#pragma once
#include <string>
#include <unordered_map>

namespace chronosynth::hardware {

struct Resource {
    enum class Type { LUT, FF, DSP, BRAM, Other };  // FF added for Phase 5
    Type type;
    std::string id;
    uint64_t capacity;
    double delay_ns;
};

class ResourceManager {
public:
    void addResource(const Resource& res) {
        capacities[res.id] = res.capacity;
        used[res.id] = 0;
        resource_types[res.id] = res.type;
    }

    bool allocate(const std::string& id, uint64_t amount) {
        if (capacities.find(id) == capacities.end()) return false;
        if (used[id] + amount > capacities[id]) return false;
        used[id] += amount;
        return true;
    }

    void deallocate(const std::string& id, uint64_t amount) {
        if (used.find(id) != used.end() && used[id] >= amount)
            used[id] -= amount;
    }

    uint64_t available(const std::string& id) const {
        auto it = capacities.find(id);
        if (it == capacities.end()) return 0;
        auto uit = used.find(id);
        uint64_t u = (uit != used.end()) ? uit->second : 0;
        return it->second - u;
    }

private:
    std::unordered_map<std::string, uint64_t> capacities;
    std::unordered_map<std::string, uint64_t> used;
    std::unordered_map<std::string, Resource::Type> resource_types;
};

} // namespace chronosynth::hardware
