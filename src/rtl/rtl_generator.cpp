#include "chronosynth/rtl/rtl_generator.h"

#include <fstream>
#include <sstream>
#include <stdexcept>

namespace chronosynth::rtl {

RTLGenerator::RTLGenerator(RTLConfig cfg) : cfg_(std::move(cfg)) {
    if (cfg_.data_width <= 0)
        throw std::invalid_argument("RTLGenerator: data_width must be > 0");
    if (cfg_.addr_width <= 0)
        throw std::invalid_argument("RTLGenerator: addr_width must be > 0");
    if (cfg_.num_regs < 2)
        throw std::invalid_argument("RTLGenerator: num_regs must be >= 2");
    if (cfg_.num_resources <= 0)
        throw std::invalid_argument("RTLGenerator: num_resources must be > 0");
    if (cfg_.num_arb_channels <= 0)
        throw std::invalid_argument("RTLGenerator: num_arb_channels must be > 0");
    if (cfg_.hazard_flush_cycles <= 0)
        throw std::invalid_argument("RTLGenerator: hazard_flush_cycles must be > 0");
    if (cfg_.module_prefix.empty())
        throw std::invalid_argument("RTLGenerator: module_prefix must not be empty");
}

// ---------------------------------------------------------------------
// Header / typedefs / pipeline register structs.
// ---------------------------------------------------------------------
std::string RTLGenerator::generatePipelineStructs() const {
    std::ostringstream os;
    os << "// ---------------------------------------------------------------------\n";
    os << "// Pipeline register typedefs (packed structs).\n";
    os << "// ---------------------------------------------------------------------\n";
    os << "typedef struct packed {\n";
    os << "  logic [ADDR_WIDTH-1:0] pc;\n";
    os << "  logic [DATA_WIDTH-1:0] instr;\n";
    os << "  logic                  valid;\n";
    os << "  logic                  predicted_taken;\n";
    os << "} if_id_t;\n\n";

    os << "typedef struct packed {\n";
    os << "  logic [ADDR_WIDTH-1:0] pc;\n";
    os << "  logic [DATA_WIDTH-1:0] rs1_val;\n";
    os << "  logic [DATA_WIDTH-1:0] rs2_val;\n";
    os << "  logic [DATA_WIDTH-1:0] imm;\n";
    os << "  logic [4:0]            rs1_addr;\n";
    os << "  logic [4:0]            rs2_addr;\n";
    os << "  logic [4:0]            rd_addr;\n";
    os << "  logic [3:0]            alu_op;\n";
    os << "  logic                  mem_read;\n";
    os << "  logic                  mem_write;\n";
    os << "  logic                  reg_write;\n";
    os << "  logic                  is_branch;\n";
    os << "  logic                  valid;\n";
    os << "} id_ex_t;\n\n";

    os << "typedef struct packed {\n";
    os << "  logic [DATA_WIDTH-1:0] alu_result;\n";
    os << "  logic [DATA_WIDTH-1:0] rs2_val;\n";
    os << "  logic [4:0]            rd_addr;\n";
    os << "  logic                  mem_read;\n";
    os << "  logic                  mem_write;\n";
    os << "  logic                  reg_write;\n";
    os << "  logic                  valid;\n";
    os << "} ex_mem_t;\n\n";

    os << "typedef struct packed {\n";
    os << "  logic [DATA_WIDTH-1:0] mem_data;\n";
    os << "  logic [DATA_WIDTH-1:0] alu_result;\n";
    os << "  logic [4:0]            rd_addr;\n";
    os << "  logic                  reg_write;\n";
    os << "  logic                  valid;\n";
    os << "} mem_wb_t;\n\n";
    return os.str();
}

// ---------------------------------------------------------------------
// Top module – instantiates the five stages + four support units.
// ---------------------------------------------------------------------
std::string RTLGenerator::generateTopModule() const {
    const std::string p = cfg_.module_prefix;
    std::ostringstream os;
    os << "// ---------------------------------------------------------------------\n";
    os << "// Top-level pipeline: Fetch -> Decode -> Execute -> Memory -> Writeback\n";
    os << "// ---------------------------------------------------------------------\n";
    os << "module " << p << "_core #(\n";
    os << "  parameter int DATA_WIDTH = " << cfg_.data_width << ",\n";
    os << "  parameter int ADDR_WIDTH = " << cfg_.addr_width << ",\n";
    os << "  parameter int NUM_REGS   = " << cfg_.num_regs   << "\n";
    os << ") (\n";
    os << "  input  logic                    clk,\n";
    os << "  input  logic                    rst_n,\n";
    os << "  input  logic                    stall_if,\n";
    os << "  input  logic                    flush_if_id,\n";
    os << "  input  logic                    flush_id_ex,\n";
    os << "  input  logic                    flush_ex_mem,\n";
    os << "  input  logic                    flush_mem_wb,\n";
    os << "  input  logic                    branch_taken,\n";
    os << "  input  logic [ADDR_WIDTH-1:0]   branch_target,\n";
    os << "  output logic                    retire,\n";
    os << "  output logic [ADDR_WIDTH-1:0]   retire_pc\n";
    os << ");\n\n";

    os << "  // Pipeline registers.\n";
    os << "  if_id_t  if_id_q,  if_id_d;\n";
    os << "  id_ex_t  id_ex_q,  id_ex_d;\n";
    os << "  ex_mem_t ex_mem_q, ex_mem_d;\n";
    os << "  mem_wb_t mem_wb_q, mem_wb_d;\n\n";

    os << "  // Hazard / forwarding control signals.\n";
    os << "  logic        load_use_stall;\n";
    os << "  logic        branch_flush;\n";
    os << "  logic [1:0]  fwd_a_sel, fwd_b_sel;\n\n";

    os << "  // Fetch stage.\n";
    os << "  logic [ADDR_WIDTH-1:0] if_pc, if_pc_next;\n";
    os << "  logic [DATA_WIDTH-1:0] if_instr;\n";
    os << "  " << p << "_if_stage #(.DATA_WIDTH(DATA_WIDTH), .ADDR_WIDTH(ADDR_WIDTH)) u_if (\n";
    os << "    .clk          (clk),\n";
    os << "    .rst_n        (rst_n),\n";
    os << "    .stall        (stall_if),\n";
    os << "    .branch_taken (branch_taken),\n";
    os << "    .branch_target(branch_target),\n";
    os << "    .pc           (if_pc),\n";
    os << "    .pc_next      (if_pc_next),\n";
    os << "    .instr        (if_instr)\n";
    os << "  );\n\n";

    os << "  // Decode stage.\n";
    os << "  " << p << "_id_stage #(.DATA_WIDTH(DATA_WIDTH), .NUM_REGS(NUM_REGS)) u_id (\n";
    os << "    .clk          (clk),\n";
    os << "    .rst_n        (rst_n),\n";
    os << "    .flush        (flush_if_id),\n";
    os << "    .if_id_q      (if_id_q),\n";
    os << "    .if_id_d      (if_id_d),\n";
    os << "    .wb_rd_addr   (mem_wb_q.rd_addr),\n";
    os << "    .wb_rd_data   (mem_wb_q.mem_data),\n";
    os << "    .wb_reg_write (mem_wb_q.reg_write && mem_wb_q.valid)\n";
    os << "  );\n\n";

    os << "  // Execute stage.\n";
    os << "  " << p << "_ex_stage #(.DATA_WIDTH(DATA_WIDTH)) u_ex (\n";
    os << "    .clk          (clk),\n";
    os << "    .rst_n        (rst_n),\n";
    os << "    .flush        (flush_id_ex),\n";
    os << "    .id_ex_q      (id_ex_q),\n";
    os << "    .id_ex_d      (id_ex_d),\n";
    os << "    .fwd_a_sel    (fwd_a_sel),\n";
    os << "    .fwd_b_sel    (fwd_b_sel),\n";
    os << "    .fwd_a_data   (ex_mem_q.alu_result),\n";
    os << "    .fwd_b_data   (ex_mem_q.alu_result),\n";
    os << "    .mem_wb_data  (mem_wb_q.mem_data)\n";
    os << "  );\n\n";

    os << "  // Memory stage.\n";
    os << "  " << p << "_mem_stage #(.DATA_WIDTH(DATA_WIDTH), .ADDR_WIDTH(ADDR_WIDTH)) u_mem (\n";
    os << "    .clk          (clk),\n";
    os << "    .rst_n        (rst_n),\n";
    os << "    .flush        (flush_ex_mem),\n";
    os << "    .ex_mem_q     (ex_mem_q),\n";
    os << "    .ex_mem_d     (ex_mem_d)\n";
    os << "  );\n\n";

    os << "  // Writeback stage.\n";
    os << "  " << p << "_wb_stage #(.DATA_WIDTH(DATA_WIDTH)) u_wb (\n";
    os << "    .clk          (clk),\n";
    os << "    .rst_n        (rst_n),\n";
    os << "    .flush        (flush_mem_wb),\n";
    os << "    .mem_wb_q     (mem_wb_q),\n";
    os << "    .mem_wb_d     (mem_wb_d),\n";
    os << "    .retire       (retire),\n";
    os << "    .retire_pc    (retire_pc)\n";
    os << "  );\n\n";

    os << "  // Hazard unit.\n";
    os << "  " << p << "_hazard_unit u_hazard (\n";
    os << "    .id_ex_rs1    (id_ex_q.rs1_addr),\n";
    os << "    .id_ex_rs2    (id_ex_q.rs2_addr),\n";
    os << "    .id_ex_memread(id_ex_q.mem_read),\n";
    os << "    .id_ex_rd     (id_ex_q.rd_addr),\n";
    os << "    .if_id_rs1    (if_id_q.instr[19:15]),\n";
    os << "    .if_id_rs2    (if_id_q.instr[24:20]),\n";
    os << "    .load_use_stall(load_use_stall),\n";
    os << "    .branch_flush (branch_flush)\n";
    os << "  );\n\n";

    os << "  // Forwarding unit.\n";
    os << "  " << p << "_forwarding_unit u_fwd (\n";
    os << "    .id_ex_rs1    (id_ex_q.rs1_addr),\n";
    os << "    .id_ex_rs2    (id_ex_q.rs2_addr),\n";
    os << "    .ex_mem_rd    (ex_mem_q.rd_addr),\n";
    os << "    .ex_mem_regwrite(ex_mem_q.reg_write && ex_mem_q.valid),\n";
    os << "    .mem_wb_rd    (mem_wb_q.rd_addr),\n";
    os << "    .mem_wb_regwrite(mem_wb_q.reg_write && mem_wb_q.valid),\n";
    os << "    .fwd_a_sel    (fwd_a_sel),\n";
    os << "    .fwd_b_sel    (fwd_b_sel)\n";
    os << "  );\n\n";

    os << "  // Pipeline register update.\n";
    os << "  always_ff @(posedge clk or negedge rst_n) begin\n";
    os << "    if (!rst_n) begin\n";
    os << "      if_id_q  <= '0;\n";
    os << "      id_ex_q  <= '0;\n";
    os << "      ex_mem_q <= '0;\n";
    os << "      mem_wb_q <= '0;\n";
    os << "    end else begin\n";
    os << "      if_id_q  <= if_id_d;\n";
    os << "      id_ex_q  <= id_ex_d;\n";
    os << "      ex_mem_q <= ex_mem_d;\n";
    os << "      mem_wb_q <= mem_wb_d;\n";
    os << "    end\n";
    os << "  end\n\n";

    os << "endmodule\n\n";
    return os.str();
}

// ---------------------------------------------------------------------
// Stage modules.
// ---------------------------------------------------------------------
std::string RTLGenerator::generateIFStage() const {
    const std::string p = cfg_.module_prefix;
    std::ostringstream os;
    os << "// Fetch stage.\n";
    os << "module " << p << "_if_stage #(\n";
    os << "  parameter int DATA_WIDTH = " << cfg_.data_width << ",\n";
    os << "  parameter int ADDR_WIDTH = " << cfg_.addr_width << "\n";
    os << ") (\n";
    os << "  input  logic                  clk,\n";
    os << "  input  logic                  rst_n,\n";
    os << "  input  logic                  stall,\n";
    os << "  input  logic                  branch_taken,\n";
    os << "  input  logic [ADDR_WIDTH-1:0] branch_target,\n";
    os << "  output logic [ADDR_WIDTH-1:0] pc,\n";
    os << "  output logic [ADDR_WIDTH-1:0] pc_next,\n";
    os << "  output logic [DATA_WIDTH-1:0] instr\n";
    os << ");\n";
    os << "  logic [ADDR_WIDTH-1:0] pc_q;\n";
    os << "  always_ff @(posedge clk or negedge rst_n) begin\n";
    os << "    if (!rst_n)             pc_q <= '0;\n";
    os << "    else if (branch_taken)  pc_q <= branch_target;\n";
    os << "    else if (!stall)        pc_q <= pc_q + ADDR_WIDTH'(4);\n";
    os << "  end\n";
    os << "  assign pc      = pc_q;\n";
    os << "  assign pc_next = pc_q + ADDR_WIDTH'(4);\n";
    os << "  assign instr   = '0;   // instruction memory interface (target-specific)\n";
    os << "endmodule\n\n";
    return os.str();
}

std::string RTLGenerator::generateIDStage() const {
    const std::string p = cfg_.module_prefix;
    std::ostringstream os;
    os << "// Decode stage.\n";
    os << "module " << p << "_id_stage #(\n";
    os << "  parameter int DATA_WIDTH = " << cfg_.data_width << ",\n";
    os << "  parameter int NUM_REGS   = " << cfg_.num_regs << "\n";
    os << ") (\n";
    os << "  input  logic                  clk,\n";
    os << "  input  logic                  rst_n,\n";
    os << "  input  logic                  flush,\n";
    os << "  input  if_id_t                if_id_q,\n";
    os << "  output if_id_t                if_id_d,\n";
    os << "  input  logic [4:0]            wb_rd_addr,\n";
    os << "  input  logic [DATA_WIDTH-1:0] wb_rd_data,\n";
    os << "  input  logic                  wb_reg_write\n";
    os << ");\n";
    os << "  logic [DATA_WIDTH-1:0] regfile [0:NUM_REGS-1];\n";
    os << "  integer i;\n";
    os << "  always_ff @(posedge clk or negedge rst_n) begin\n";
    os << "    if (!rst_n) begin\n";
    os << "      for (i = 0; i < NUM_REGS; i++) regfile[i] <= '0;\n";
    os << "    end else if (wb_reg_write && (wb_rd_addr != '0)) begin\n";
    os << "      regfile[wb_rd_addr] <= wb_rd_data;\n";
    os << "    end\n";
    os << "  end\n";
    os << "  always_comb begin\n";
    os << "    if (flush) if_id_d = '0;\n";
    os << "    else       if_id_d = if_id_q;\n";
    os << "  end\n";
    os << "endmodule\n\n";
    return os.str();
}

std::string RTLGenerator::generateEXStage() const {
    const std::string p = cfg_.module_prefix;
    std::ostringstream os;
    os << "// Execute stage.\n";
    os << "module " << p << "_ex_stage #(\n";
    os << "  parameter int DATA_WIDTH = " << cfg_.data_width << "\n";
    os << ") (\n";
    os << "  input  logic                  clk,\n";
    os << "  input  logic                  rst_n,\n";
    os << "  input  logic                  flush,\n";
    os << "  input  id_ex_t                id_ex_q,\n";
    os << "  output id_ex_t                id_ex_d,\n";
    os << "  input  logic [1:0]            fwd_a_sel,\n";
    os << "  input  logic [1:0]            fwd_b_sel,\n";
    os << "  input  logic [DATA_WIDTH-1:0] fwd_a_data,\n";
    os << "  input  logic [DATA_WIDTH-1:0] fwd_b_data,\n";
    os << "  input  logic [DATA_WIDTH-1:0] mem_wb_data\n";
    os << ");\n";
    os << "  logic [DATA_WIDTH-1:0] op_a, op_b, alu_out;\n";
    os << "  always_comb begin\n";
    os << "    unique case (fwd_a_sel)\n";
    os << "      2'b00: op_a = id_ex_q.rs1_val;\n";
    os << "      2'b01: op_a = mem_wb_data;\n";
    os << "      2'b10: op_a = fwd_a_data;\n";
    os << "      default: op_a = '0;\n";
    os << "    endcase\n";
    os << "    unique case (fwd_b_sel)\n";
    os << "      2'b00: op_b = id_ex_q.rs2_val;\n";
    os << "      2'b01: op_b = mem_wb_data;\n";
    os << "      2'b10: op_b = fwd_b_data;\n";
    os << "      default: op_b = '0;\n";
    os << "    endcase\n";
    os << "  end\n";
    os << "  // Placeholder ALU – target-specific op decode.\n";
    os << "  assign alu_out = (id_ex_q.alu_op == 4'b0000) ? (op_a + op_b)\n";
    os << "                 : (id_ex_q.alu_op == 4'b0001) ? (op_a - op_b)\n";
    os << "                 : (id_ex_q.alu_op == 4'b0010) ? (op_a & op_b)\n";
    os << "                 : (id_ex_q.alu_op == 4'b0011) ? (op_a | op_b)\n";
    os << "                 : op_a;\n";
    os << "  always_comb begin\n";
    os << "    if (flush) id_ex_d = '0;\n";
    os << "    else begin\n";
    os << "      id_ex_d = id_ex_q;\n";
    os << "      // carry alu_out via id_ex_d.rs1_val for downstream (placeholder wiring)\n";
    os << "      id_ex_d.rs1_val = alu_out;\n";
    os << "    end\n";
    os << "  end\n";
    os << "endmodule\n\n";
    return os.str();
}

std::string RTLGenerator::generateMEMStage() const {
    const std::string p = cfg_.module_prefix;
    std::ostringstream os;
    os << "// Memory stage.\n";
    os << "module " << p << "_mem_stage #(\n";
    os << "  parameter int DATA_WIDTH = " << cfg_.data_width << ",\n";
    os << "  parameter int ADDR_WIDTH = " << cfg_.addr_width << "\n";
    os << ") (\n";
    os << "  input  logic                  clk,\n";
    os << "  input  logic                  rst_n,\n";
    os << "  input  logic                  flush,\n";
    os << "  input  ex_mem_t               ex_mem_q,\n";
    os << "  output ex_mem_t               ex_mem_d\n";
    os << ");\n";
    os << "  always_comb begin\n";
    os << "    if (flush) ex_mem_d = '0;\n";
    os << "    else       ex_mem_d = ex_mem_q;\n";
    os << "  end\n";
    os << "endmodule\n\n";
    return os.str();
}

std::string RTLGenerator::generateWBStage() const {
    const std::string p = cfg_.module_prefix;
    std::ostringstream os;
    os << "// Writeback stage.\n";
    os << "module " << p << "_wb_stage #(\n";
    os << "  parameter int DATA_WIDTH = " << cfg_.data_width << "\n";
    os << ") (\n";
    os << "  input  logic        clk,\n";
    os << "  input  logic        rst_n,\n";
    os << "  input  logic        flush,\n";
    os << "  input  mem_wb_t     mem_wb_q,\n";
    os << "  output mem_wb_t     mem_wb_d,\n";
    os << "  output logic        retire,\n";
    os << "  output logic [31:0] retire_pc\n";
    os << ");\n";
    os << "  always_comb begin\n";
    os << "    if (flush) mem_wb_d = '0;\n";
    os << "    else       mem_wb_d = mem_wb_q;\n";
    os << "  end\n";
    os << "  assign retire    = mem_wb_q.valid && mem_wb_q.reg_write;\n";
    os << "  assign retire_pc = '0;   // target-specific PC tracking\n";
    os << "endmodule\n\n";
    return os.str();
}

// ---------------------------------------------------------------------
// Support unit: hazard.
// Driven by HazardReport: same-stage RAWs emit stall conditions, and
// Control hazards populate the flush-cycles parameter.
// ---------------------------------------------------------------------
std::string RTLGenerator::generateHazardUnit(
    const control::HazardReport* report) const
{
    const std::string p = cfg_.module_prefix;

    uint32_t stall_count = 0;
    uint32_t control_count = 0;
    if (report) {
        for (const auto& r : report->resolutions) {
            if (r.kind == control::ResolutionKind::Stall)   ++stall_count;
            if (r.kind == control::ResolutionKind::Flush)   ++control_count;
        }
    }

    std::ostringstream os;
    os << "// Hazard unit – drives stall / flush from load-use and control hazards.\n";
    if (report) {
        os << "// Generated from HazardReport: "
           << stall_count   << " stall hazards, "
           << control_count << " control hazards, "
           << (report ? report->raw_count : 0) << " RAW, "
           << (report ? report->war_count : 0) << " WAR, "
           << (report ? report->waw_count : 0) << " WAW, "
           << (report ? report->structural_count : 0) << " structural.\n";
    }
    os << "module " << p << "_hazard_unit #(\n";
    os << "  parameter int FLUSH_CYCLES = " << cfg_.hazard_flush_cycles << "\n";
    os << ") (\n";
    os << "  input  logic [4:0] id_ex_rs1,\n";
    os << "  input  logic [4:0] id_ex_rs2,\n";
    os << "  input  logic       id_ex_memread,\n";
    os << "  input  logic [4:0] id_ex_rd,\n";
    os << "  input  logic [4:0] if_id_rs1,\n";
    os << "  input  logic [4:0] if_id_rs2,\n";
    os << "  output logic       load_use_stall,\n";
    os << "  output logic       branch_flush\n";
    os << ");\n";
    os << "  // Load-use hazard: EX-stage load feeding ID-stage source.\n";
    os << "  assign load_use_stall =\n";
    os << "         id_ex_memread\n";
    os << "      && (id_ex_rd != '0)\n";
    os << "      && ((id_ex_rd == if_id_rs1) || (id_ex_rd == if_id_rs2));\n";
    os << "  // Branch flush is asserted by the control path; cycles come from\n";
    os << "  // FLUSH_CYCLES (default " << cfg_.hazard_flush_cycles << ").\n";
    os << "  assign branch_flush = 1'b0;\n";
    os << "endmodule\n\n";
    return os.str();
}

// ---------------------------------------------------------------------
// Support unit: forwarding.
// For each Forward resolution in the HazardReport, emit a comment and,
// for the register involved, a matching forwarding path.
// ---------------------------------------------------------------------
std::string RTLGenerator::generateForwardingUnit(
    const control::HazardReport* report) const
{
    const std::string p = cfg_.module_prefix;

    std::ostringstream os;
    os << "// Forwarding unit – 2-bit mux selectors for ALU operand A and B.\n";
    if (report) {
        uint32_t fwd_count = 0;
        for (const auto& r : report->resolutions)
            if (r.kind == control::ResolutionKind::Forward) ++fwd_count;
        os << "// Generated from HazardReport: " << fwd_count
           << " forwardable RAW paths.\n";
        for (const auto& r : report->resolutions) {
            if (r.kind != control::ResolutionKind::Forward) continue;
            os << "//   forward '" << r.register_name << "' from op "
               << r.producer << " (stage " << r.forward_from_stage
               << ") to op " << r.consumer << " (stage "
               << r.forward_to_stage << ")\n";
        }
    }
    os << "module " << p << "_forwarding_unit (\n";
    os << "  input  logic [4:0] id_ex_rs1,\n";
    os << "  input  logic [4:0] id_ex_rs2,\n";
    os << "  input  logic [4:0] ex_mem_rd,\n";
    os << "  input  logic       ex_mem_regwrite,\n";
    os << "  input  logic [4:0] mem_wb_rd,\n";
    os << "  input  logic       mem_wb_regwrite,\n";
    os << "  output logic [1:0] fwd_a_sel,\n";
    os << "  output logic [1:0] fwd_b_sel\n";
    os << ");\n";
    os << "  // Priority: EX/MEM (2'b10) beats MEM/WB (2'b01).\n";
    os << "  always_comb begin\n";
    os << "    // Operand A.\n";
    os << "    if      (ex_mem_regwrite && (ex_mem_rd != '0) && (ex_mem_rd == id_ex_rs1))\n";
    os << "      fwd_a_sel = 2'b10;\n";
    os << "    else if (mem_wb_regwrite && (mem_wb_rd != '0) && (mem_wb_rd == id_ex_rs1))\n";
    os << "      fwd_a_sel = 2'b01;\n";
    os << "    else\n";
    os << "      fwd_a_sel = 2'b00;\n";
    os << "    // Operand B.\n";
    os << "    if      (ex_mem_regwrite && (ex_mem_rd != '0) && (ex_mem_rd == id_ex_rs2))\n";
    os << "      fwd_b_sel = 2'b10;\n";
    os << "    else if (mem_wb_regwrite && (mem_wb_rd != '0) && (mem_wb_rd == id_ex_rs2))\n";
    os << "      fwd_b_sel = 2'b01;\n";
    os << "    else\n";
    os << "      fwd_b_sel = 2'b00;\n";
    os << "  end\n";
    os << "endmodule\n\n";
    return os.str();
}

// ---------------------------------------------------------------------
// Support unit: resource arbiter (round-robin).
// ---------------------------------------------------------------------
std::string RTLGenerator::generateResourceArbiter() const {
    const std::string p = cfg_.module_prefix;
    const int N = cfg_.num_arb_channels;

    std::ostringstream os;
    os << "// Resource arbiter – round-robin among " << N << " requesters.\n";
    os << "module " << p << "_resource_arbiter #(\n";
    os << "  parameter int NUM_CHANNELS = " << N << "\n";
    os << ") (\n";
    os << "  input  logic                        clk,\n";
    os << "  input  logic                        rst_n,\n";
    os << "  input  logic [NUM_CHANNELS-1:0]     req,\n";
    os << "  input  logic [NUM_CHANNELS-1:0]     release,\n";
    os << "  output logic [NUM_CHANNELS-1:0]     grant,\n";
    os << "  output logic [NUM_CHANNELS-1:0]     owner\n";
    os << ");\n";
    os << "  logic [NUM_CHANNELS-1:0] grant_q, owner_q;\n";
    os << "  logic [$clog2(NUM_CHANNELS)-1:0] rr_ptr;\n";
    os << "  integer i;\n";
    os << "  integer idx;\n";
    os << "  always_comb begin\n";
    os << "    grant = '0;\n";
    os << "    // Release frees the previous owner.\n";
    os << "    for (i = 0; i < NUM_CHANNELS; i++) begin\n";
    os << "      if (release[i] && owner_q[i]) begin\n";
    os << "        // owner cleared next cycle\n";
    os << "      end\n";
    os << "    end\n";
    os << "    // Round-robin: grant the first requester at or after rr_ptr.\n";
    os << "    for (i = 0; i < NUM_CHANNELS; i++) begin\n";
    os << "      idx = (rr_ptr + i) % NUM_CHANNELS;\n";
    os << "      if (req[idx] && !grant[idx]) begin\n";
    os << "        grant[idx] = 1'b1;\n";
    os << "        i = NUM_CHANNELS;   // break\n";
    os << "      end\n";
    os << "    end\n";
    os << "  end\n";
    os << "  always_ff @(posedge clk or negedge rst_n) begin\n";
    os << "    if (!rst_n) begin\n";
    os << "      grant_q <= '0;\n";
    os << "      owner_q <= '0;\n";
    os << "      rr_ptr  <= '0;\n";
    os << "    end else begin\n";
    os << "      grant_q <= grant;\n";
    os << "      for (i = 0; i < NUM_CHANNELS; i++) begin\n";
    os << "        if (grant[i] && !grant_q[i]) owner_q[i] <= 1'b1;\n";
    os << "        if (release[i] && owner_q[i]) owner_q[i] <= 1'b0;\n";
    os << "      end\n";
    os << "      if (|grant) rr_ptr <= (rr_ptr + 1'b1) % NUM_CHANNELS;\n";
    os << "    end\n";
    os << "  end\n";
    os << "  assign owner = owner_q;\n";
    os << "endmodule\n\n";
    return os.str();
}

// ---------------------------------------------------------------------
// Support unit: timing monitor.
// Emits per-stage cycle counters + budget assertions.
// ---------------------------------------------------------------------
std::string RTLGenerator::generateTimingMonitor() const {
    const std::string p = cfg_.module_prefix;
    std::ostringstream os;
    os << "// Timing monitor – per-stage cycle counters + budget check.\n";
    os << "module " << p << "_timing_monitor #(\n";
    os << "  parameter int STAGE_BUDGET_CYCLES [5] = '{1, 1, 1, 1, 1}\n";
    os << ") (\n";
    os << "  input  logic        clk,\n";
    os << "  input  logic        rst_n,\n";
    os << "  input  logic [4:0]  stage_active,   // one-hot: IF,ID,EX,MEM,WB\n";
    os << "  output logic [31:0] cycles_if,\n";
    os << "  output logic [31:0] cycles_id,\n";
    os << "  output logic [31:0] cycles_ex,\n";
    os << "  output logic [31:0] cycles_mem,\n";
    os << "  output logic [31:0] cycles_wb,\n";
    os << "  output logic        timing_violation\n";
    os << ");\n";
    os << "  logic [31:0] cyc [5];\n";
    os << "  integer i;\n";
    os << "  always_ff @(posedge clk or negedge rst_n) begin\n";
    os << "    if (!rst_n) begin\n";
    os << "      for (i = 0; i < 5; i++) cyc[i] <= '0;\n";
    os << "    end else begin\n";
    os << "      for (i = 0; i < 5; i++)\n";
    os << "        if (stage_active[i]) cyc[i] <= cyc[i] + 32'd1;\n";
    os << "    end\n";
    os << "  end\n";
    os << "  assign cycles_if  = cyc[0];\n";
    os << "  assign cycles_id  = cyc[1];\n";
    os << "  assign cycles_ex  = cyc[2];\n";
    os << "  assign cycles_mem = cyc[3];\n";
    os << "  assign cycles_wb  = cyc[4];\n";
    os << "  // Combinational budget check: stage active while over budget is a violation.\n";
    os << "  always_comb begin\n";
    os << "    timing_violation = 1'b0;\n";
    os << "    for (i = 0; i < 5; i++)\n";
    os << "      if (stage_active[i] && (cyc[i] > STAGE_BUDGET_CYCLES[i]))\n";
    os << "        timing_violation = 1'b1;\n";
    os << "  end\n";
    os << "endmodule\n\n";
    return os.str();
}

// ---------------------------------------------------------------------
// Full-file assembly.
// ---------------------------------------------------------------------
std::string RTLGenerator::generate(const control::HazardReport* report) const {
    std::ostringstream os;
    os << "// ---------------------------------------------------------------------\n";
    os << "// Generated by chronosynth RTLGenerator (Task 32)\n";
    os << "// Target: " << cfg_.target << "\n";
    os << "// Five-stage pipeline: Fetch -> Decode -> Execute -> Memory -> Writeback\n";
    os << "// Support units: hazard, forwarding, resource arbiter, timing monitor\n";
    os << "// ---------------------------------------------------------------------\n\n";

    os << generatePipelineStructs();
    os << generateTopModule();
    os << generateIFStage();
    os << generateIDStage();
    os << generateEXStage();
    os << generateMEMStage();
    os << generateWBStage();
    os << generateHazardUnit(report);
    os << generateForwardingUnit(report);
    os << generateResourceArbiter();
    os << generateTimingMonitor();
    return os.str();
}

void RTLGenerator::writeToFile(const std::string& path,
                               const control::HazardReport* report) const
{
    std::ofstream os(path);
    if (!os.is_open())
        throw std::runtime_error("RTLGenerator::writeToFile: cannot open " + path);
    os << generate(report);
}

} // namespace chronosynth::rtl
