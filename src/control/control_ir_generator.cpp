#include "chronosynth/control/control_ir_generator.h"
#include "chronosynth/hardware/decoder_model.h"
#include <algorithm>
#include <fstream>
#include <stdexcept>
#include <cstring>

namespace chronosynth::control {

std::string opcodeToString(Opcode op) {
    switch (op) {
        case Opcode::PULSE:    return "PULSE";
        case Opcode::DIGITAL:  return "DIGITAL";
        case Opcode::MEASURE:  return "MEASURE";
        case Opcode::FEEDBACK: return "FEEDBACK";
        case Opcode::WAIT:     return "WAIT";
        case Opcode::MERGE:    return "MERGE";
    }
    throw std::runtime_error("opcodeToString: unhandled Opcode enum value");
}

Opcode stringToOpcode(const std::string& str) {
    if (str == "PULSE")    return Opcode::PULSE;
    if (str == "DIGITAL")  return Opcode::DIGITAL;
    if (str == "MEASURE")  return Opcode::MEASURE;
    if (str == "FEEDBACK") return Opcode::FEEDBACK;
    if (str == "WAIT")     return Opcode::WAIT;
    if (str == "MERGE")    return Opcode::MERGE;
    throw std::invalid_argument("stringToOpcode: unknown opcode '" + str + "'");
}

std::vector<Instruction> generateInstructions(
    const std::vector<scheduling::Operation>& ops,
    const scheduling::Schedule& schedule,
    const ControlIRConfig& config)
{
    std::vector<Instruction> instructions;
    for (const auto& op : ops) {
        auto it = schedule.start_times.find(op.id);
        if (it == schedule.start_times.end()) continue;
        Opcode opcode = stringToOpcode(op.opcode);
        Instruction inst;
        inst.start_time_ns = it->second;
        inst.duration_ns   = op.latency_ns;
        inst.opcode        = opcode;
        inst.resource_id   = op.resource;

        switch (opcode) {
            case Opcode::PULSE:
                inst.parameters = {"amplitude=" + config.pulse_amplitude,
                                   "frequency=" + config.pulse_frequency};
                break;
            case Opcode::MEASURE:
                inst.parameters = {"integration_time=" + config.measure_integration};
                break;
            case Opcode::FEEDBACK:
                inst.parameters = {"destination=" + config.feedback_destination};
                if (op.latency_ns == 0) {
                    chronosynth::hardware::DecoderModel decoder;
                    inst.duration_ns = decoder.send_latency_ns;
                }
                break;
            case Opcode::DIGITAL:
            case Opcode::WAIT:
                inst.parameters = {};
                break;
            case Opcode::MERGE:
                inst.parameters = {};
                break;
        }
        instructions.push_back(inst);
    }
    std::sort(instructions.begin(), instructions.end(),
              [](const Instruction& a, const Instruction& b) {
                  return a.start_time_ns < b.start_time_ns;
              });
    return instructions;
}

std::vector<Instruction> insertWaitInstructions(
    const std::vector<Instruction>& instructions,
    uint64_t min_gap_ns)
{
    std::vector<Instruction> out;
    if (instructions.empty()) return out;
    out.reserve(instructions.size() + 4);
    out.push_back(instructions[0]);
    for (size_t i = 1; i < instructions.size(); ++i) {
        const auto& prev = out.back();
        const auto& cur  = instructions[i];
        uint64_t prev_end = prev.start_time_ns + prev.duration_ns;
        if (cur.start_time_ns > prev_end + min_gap_ns) {
            Instruction wait;
            wait.start_time_ns = prev_end;
            wait.duration_ns   = cur.start_time_ns - prev_end;
            wait.opcode        = Opcode::WAIT;
            wait.resource_id   = "idle";
            out.push_back(wait);
        }
        out.push_back(cur);
    }
    return out;
}

nlohmann::json instructionsToJson(
    const std::vector<Instruction>& instructions,
    const ControlIRMetadata& meta)
{
    nlohmann::json arr = nlohmann::json::array();
    for (const auto& inst : instructions) {
        nlohmann::json obj;
        obj["start_time_ns"] = inst.start_time_ns;
        obj["duration_ns"]   = inst.duration_ns;
        obj["opcode"]        = opcodeToString(inst.opcode);
        obj["resource_id"]   = inst.resource_id;
        obj["parameters"]    = inst.parameters;
        arr.push_back(obj);
    }
    nlohmann::json doc;
    doc["version"]           = meta.version;
    doc["target"]            = meta.target;
    doc["round_deadline_ns"] = meta.round_deadline_ns;
    doc["instructions"]      = arr;
    return doc;
}

void writeControlIRJson(
    const std::vector<Instruction>& instructions,
    const std::string& path,
    const ControlIRMetadata& meta)
{
    std::ofstream os(path);
    if (!os.is_open())
        throw std::runtime_error("writeControlIRJson: cannot open " + path);
    os << instructionsToJson(instructions, meta).dump(2) << std::endl;
}

// ---- Binary helpers ----

static void writeU32(std::ofstream& os, uint32_t v) {
    os.write(reinterpret_cast<const char*>(&v), sizeof(v));
}
static void writeU64(std::ofstream& os, uint64_t v) {
    os.write(reinterpret_cast<const char*>(&v), sizeof(v));
}
static void writeU8(std::ofstream& os, uint8_t v) {
    os.write(reinterpret_cast<const char*>(&v), sizeof(v));
}
static void writeStr(std::ofstream& os, const std::string& s) {
    writeU32(os, static_cast<uint32_t>(s.size()));
    os.write(s.data(), static_cast<std::streamsize>(s.size()));
}

void writeControlIRBinary(
    const std::vector<Instruction>& instructions,
    const std::string& path,
    const ControlIRMetadata& meta)
{
    std::ofstream os(path, std::ios::binary);
    if (!os.is_open())
        throw std::runtime_error("writeControlIRBinary: cannot open " + path);

    const char magic[4] = {'C','H','I','R'};
    os.write(magic, 4);
    writeU32(os, static_cast<uint32_t>(meta.version));
    writeStr(os, meta.target);
    writeU64(os, meta.round_deadline_ns);
    writeU64(os, static_cast<uint64_t>(instructions.size()));

    for (const auto& inst : instructions) {
        writeU64(os, inst.start_time_ns);
        writeU64(os, inst.duration_ns);
        writeU8 (os, static_cast<uint8_t>(inst.opcode));
        writeStr(os, inst.resource_id);
        writeU32(os, static_cast<uint32_t>(inst.parameters.size()));
        for (const auto& p : inst.parameters) writeStr(os, p);
    }
}

static uint32_t readU32(std::ifstream& is) {
    uint32_t v = 0; is.read(reinterpret_cast<char*>(&v), sizeof(v)); return v;
}
static uint64_t readU64(std::ifstream& is) {
    uint64_t v = 0; is.read(reinterpret_cast<char*>(&v), sizeof(v)); return v;
}
static uint8_t readU8(std::ifstream& is) {
    uint8_t v = 0; is.read(reinterpret_cast<char*>(&v), sizeof(v)); return v;
}
static std::string readStr(std::ifstream& is) {
    uint32_t n = readU32(is);
    std::string s(n, '\0');
    if (n) is.read(&s[0], static_cast<std::streamsize>(n));
    return s;
}

std::vector<Instruction> readControlIRJson(const std::string& path) {
    std::ifstream is(path);
    if (!is.is_open())
        throw std::runtime_error("readControlIRJson: cannot open " + path);
    nlohmann::json doc; is >> doc;
    std::vector<Instruction> out;
    for (const auto& obj : doc.at("instructions")) {
        Instruction inst;
        inst.start_time_ns = obj.at("start_time_ns").get<uint64_t>();
        inst.duration_ns   = obj.at("duration_ns").get<uint64_t>();
        inst.opcode        = stringToOpcode(obj.at("opcode").get<std::string>());
        inst.resource_id   = obj.at("resource_id").get<std::string>();
        inst.parameters    = obj.at("parameters").get<std::vector<std::string>>();
        out.push_back(inst);
    }
    return out;
}

std::vector<Instruction> readControlIRBinary(const std::string& path) {
    std::ifstream is(path, std::ios::binary);
    if (!is.is_open())
        throw std::runtime_error("readControlIRBinary: cannot open " + path);
    char magic[4] = {0,0,0,0};
    is.read(magic, 4);
    if (std::memcmp(magic, "CHIR", 4) != 0)
        throw std::runtime_error("readControlIRBinary: bad magic in " + path);
    (void)readU32(is);  // version
    (void)readStr(is);  // target
    (void)readU64(is);  // round_deadline_ns
    uint64_t n = readU64(is);
    std::vector<Instruction> out;
    out.reserve(n);
    for (uint64_t i = 0; i < n; ++i) {
        Instruction inst;
        inst.start_time_ns = readU64(is);
        inst.duration_ns   = readU64(is);
        inst.opcode        = static_cast<Opcode>(readU8(is));
        inst.resource_id   = readStr(is);
        uint32_t np = readU32(is);
        for (uint32_t j = 0; j < np; ++j) inst.parameters.push_back(readStr(is));
        out.push_back(inst);
    }
    return out;
}

} // namespace chronosynth::control
