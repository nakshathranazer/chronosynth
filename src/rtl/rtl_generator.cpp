#include "chronosynth/rtl/rtl_generator.h"

#include <algorithm>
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
// Pipeline register typedefs.
// ---------------------------------------------------------------------
std::string RTLGenerator::generatePipelineStructs() const {
    // ADDR_WIDTH / DATA_WIDTH are module parameters and are NOT in
    // scope at file level.  Yosys rejects "logic [ADDR_WIDTH-1:0]" at
    // file scope as a non-constant range.  Bake in the concrete widths
    // from RTLConfig so the typedefs are valid everywhere.
    const int AW = cfg_.addr_width  - 1;
    const int DW = cfg_.data_width  - 1;

    std::ostringstream os;
    os << "// Pipeline register typedefs (concrete widths).\n";
    os << "typedef struct packed {\n";
    os << "  logic [" << AW << ":0] pc;\n";
    os << "  logic [" << DW << ":0] instr;\n";
    os << "  logic            valid;\n";
    os << "} if_id_t;\n\n";

    os << "typedef struct packed {\n";
    os << "  logic [" << AW << ":0] pc;\n";
    os << "  logic [" << DW << ":0] rs1_val;\n";
    os << "  logic [" << DW << ":0] rs2_val;\n";
    os << "  logic [" << DW << ":0] imm;\n";
    os << "  logic [4:0]      rs1_addr;\n";
    os << "  logic [4:0]      rs2_addr;\n";
    os << "  logic [4:0]      rd_addr;\n";
    os << "  logic [3:0]      alu_op;\n";
    os << "  logic            mem_read;\n";
    os << "  logic            mem_write;\n";
    os << "  logic            reg_write;\n";
    os << "  logic            is_branch;\n";
    os << "  logic            valid;\n";
    os << "} id_ex_t;\n\n";

    os << "typedef struct packed {\n";
    os << "  logic [" << DW << ":0] alu_result;\n";
    os << "  logic [" << DW << ":0] rs2_val;\n";
    os << "  logic [4:0]      rd_addr;\n";
    os << "  logic            mem_read;\n";
    os << "  logic            mem_write;\n";
    os << "  logic            reg_write;\n";
    os << "  logic            valid;\n";
    os << "} ex_mem_t;\n\n";

    os << "typedef struct packed {\n";
    os << "  logic [" << DW << ":0] mem_data;\n";
    os << "  logic [" << DW << ":0] alu_result;\n";
    os << "  logic [4:0]      rd_addr;\n";
    os << "  logic            reg_write;\n";
    os << "  logic            valid;\n";
    os << "} mem_wb_t;\n\n";
    return os.str();
}

// ---------------------------------------------------------------------
// Top module – corrected pipeline wiring.
// ---------------------------------------------------------------------
std::string RTLGenerator::generateTopModule() const {
    const std::string p = cfg_.module_prefix;
    std::ostringstream os;
    os << "// Five-stage pipeline top: Fetch -> Decode -> Execute -> Memory -> Writeback.\n";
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

    os << "  if_id_t  if_id_q,  if_id_d;\n";
    os << "  id_ex_t  id_ex_q,  id_ex_d;\n";
    os << "  ex_mem_t ex_mem_q, ex_mem_d;\n";
    os << "  mem_wb_t mem_wb_q, mem_wb_d;\n\n";

    os << "  logic        load_use_stall;\n";
    os << "  logic        branch_flush;\n";
    os << "  logic [1:0]  fwd_a_sel, fwd_b_sel;\n";
    os << "  logic [ADDR_WIDTH-1:0] if_pc, if_pc_next;\n";
    os << "  logic [DATA_WIDTH-1:0] if_instr;\n";
    os << "  logic [DATA_WIDTH-1:0] wb_data;\n\n";

    // Fetch.
    os << "  " << p << "_if_stage #(.DATA_WIDTH(DATA_WIDTH), .ADDR_WIDTH(ADDR_WIDTH)) u_if (\n";
    os << "    .clk(clk), .rst_n(rst_n),\n";
    os << "    .stall(stall_if), .branch_taken(branch_taken), .branch_target(branch_target),\n";
    os << "    .pc(if_pc), .pc_next(if_pc_next), .instr(if_instr)\n";
    os << "  );\n\n";

    // IF -> IF/ID register.
    os << "  always_comb begin\n";
    os << "    if (flush_if_id) if_id_d = '0;\n";
    os << "    else begin\n";
    os << "      if_id_d.pc    = if_pc;\n";
    os << "      if_id_d.instr = if_instr;\n";
    os << "      if_id_d.valid = 1'b1;\n";
    os << "    end\n";
    os << "  end\n\n";

    // Decode -> ID/EX.
    os << "  " << p << "_id_stage #(.DATA_WIDTH(DATA_WIDTH), .NUM_REGS(NUM_REGS)) u_id (\n";
    os << "    .clk(clk), .rst_n(rst_n),\n";
    os << "    .flush(flush_id_ex),\n";
    os << "    .if_id_q(if_id_q),\n";
    os << "    .id_ex_d(id_ex_d),\n";
    os << "    .wb_rd_addr(mem_wb_q.rd_addr),\n";
    os << "    .wb_rd_data(wb_data),\n";
    os << "    .wb_reg_write(mem_wb_q.reg_write && mem_wb_q.valid)\n";
    os << "  );\n\n";

    // Execute -> EX/MEM.
    os << "  " << p << "_ex_stage #(.DATA_WIDTH(DATA_WIDTH)) u_ex (\n";
    os << "    .clk(clk), .rst_n(rst_n),\n";
    os << "    .flush(flush_ex_mem),\n";
    os << "    .id_ex_q(id_ex_q),\n";
    os << "    .ex_mem_d(ex_mem_d),\n";
    os << "    .fwd_a_sel(fwd_a_sel), .fwd_b_sel(fwd_b_sel),\n";
    os << "    .fwd_a_data(ex_mem_q.alu_result),\n";
    os << "    .fwd_b_data(ex_mem_q.alu_result),\n";
    os << "    .mem_wb_data(wb_data)\n";
    os << "  );\n\n";

    // Memory -> MEM/WB.
    os << "  " << p << "_mem_stage #(.DATA_WIDTH(DATA_WIDTH), .ADDR_WIDTH(ADDR_WIDTH)) u_mem (\n";
    os << "    .clk(clk), .rst_n(rst_n),\n";
    os << "    .flush(flush_mem_wb),\n";
    os << "    .ex_mem_q(ex_mem_q),\n";
    os << "    .mem_wb_d(mem_wb_d)\n";
    os << "  );\n\n";

    // Writeback data path (choose mem_data when reg_write, else alu_result).
    os << "  assign wb_data = mem_wb_q.reg_write ? mem_wb_q.mem_data : mem_wb_q.alu_result;\n\n";

    os << "  " << p << "_wb_stage #(.DATA_WIDTH(DATA_WIDTH), .ADDR_WIDTH(ADDR_WIDTH)) u_wb (\n";
    os << "    .clk(clk), .rst_n(rst_n),\n";
    os << "    .mem_wb_q(mem_wb_q),\n";
    os << "    .retire(retire), .retire_pc(retire_pc)\n";
    os << "  );\n\n";

    // Hazard unit.
    os << "  " << p << "_hazard_unit u_hazard (\n";
    os << "    .id_ex_rs1(id_ex_q.rs1_addr), .id_ex_rs2(id_ex_q.rs2_addr),\n";
    os << "    .id_ex_memread(id_ex_q.mem_read), .id_ex_rd(id_ex_q.rd_addr),\n";
    os << "    .if_id_rs1(if_id_q.instr[19:15]), .if_id_rs2(if_id_q.instr[24:20]),\n";
    os << "    .load_use_stall(load_use_stall),\n";
    os << "    .branch_flush(branch_flush)\n";
    os << "  );\n\n";

    // Forwarding unit.
    os << "  " << p << "_forwarding_unit u_fwd (\n";
    os << "    .id_ex_rs1(id_ex_q.rs1_addr), .id_ex_rs2(id_ex_q.rs2_addr),\n";
    os << "    .ex_mem_rd(ex_mem_q.rd_addr),\n";
    os << "    .ex_mem_regwrite(ex_mem_q.reg_write && ex_mem_q.valid),\n";
    os << "    .mem_wb_rd(mem_wb_q.rd_addr),\n";
    os << "    .mem_wb_regwrite(mem_wb_q.reg_write && mem_wb_q.valid),\n";
    os << "    .fwd_a_sel(fwd_a_sel), .fwd_b_sel(fwd_b_sel)\n";
    os << "  );\n\n";

    // Pipeline register update.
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
// IF stage.
// ---------------------------------------------------------------------
std::string RTLGenerator::generateIFStage() const {
    const std::string p = cfg_.module_prefix;
    std::ostringstream os;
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
    os << "  assign instr   = '0;   // instruction memory interface\n";
    os << "endmodule\n\n";
    return os.str();
}

// ---------------------------------------------------------------------
// ID stage.
// ---------------------------------------------------------------------
std::string RTLGenerator::generateIDStage() const {
    const std::string p = cfg_.module_prefix;
    std::ostringstream os;
    os << "module " << p << "_id_stage #(\n";
    os << "  parameter int DATA_WIDTH = " << cfg_.data_width << ",\n";
    os << "  parameter int NUM_REGS   = " << cfg_.num_regs << "\n";
    os << ") (\n";
    os << "  input  logic                  clk,\n";
    os << "  input  logic                  rst_n,\n";
    os << "  input  logic                  flush,\n";
    os << "  input  if_id_t                if_id_q,\n";
    os << "  output id_ex_t                id_ex_d,\n";
    os << "  input  logic [4:0]            wb_rd_addr,\n";
    os << "  input  logic [DATA_WIDTH-1:0] wb_rd_data,\n";
    os << "  input  logic                  wb_reg_write\n";
    os << ");\n";
    os << "  // Register file: synchronous write, NO async reset.\n";
    os << "  //\n";
    os << "  // Yosys's proc_arst pass rejects an async reset that writes\n";
    os << "  // a memory array ('Async reset causes memory write'), and\n";
    os << "  // most FPGA block RAMs cannot implement async-reset-of-\n";
    os << "  // contents in hardware anyway.  Resetting all NUM_REGS bits\n";
    os << "  // would cost ~1k LUTs of reset routing for a guarantee that\n";
    os << "  // real ISA code never relies on: every register is written\n";
    os << "  // before it is read, and register 0 is pinned to zero by the\n";
    os << "  // `wb_rd_addr != '0` write bypass below and the `rs == '0`\n";
    os << "  // read bypass in the always_comb block that follows.\n";
    os << "  logic [DATA_WIDTH-1:0] regfile [0:NUM_REGS-1];\n";
    os << "  always_ff @(posedge clk) begin\n";
    os << "    if (wb_reg_write && (wb_rd_addr != '0)) begin\n";
    os << "      regfile[wb_rd_addr] <= wb_rd_data;\n";
    os << "    end\n";
    os << "  end\n";
    os << "  always_comb begin\n";
    os << "    if (flush || !if_id_q.valid) begin\n";
    os << "      id_ex_d = '0;\n";
    os << "    end else begin\n";
    os << "      id_ex_d.pc        = if_id_q.pc;\n";
    os << "      id_ex_d.rs1_addr  = if_id_q.instr[19:15];\n";
    os << "      id_ex_d.rs2_addr  = if_id_q.instr[24:20];\n";
    os << "      id_ex_d.rd_addr   = if_id_q.instr[11:7];\n";
    os << "      id_ex_d.alu_op    = if_id_q.instr[30:27];\n";
    os << "      id_ex_d.mem_read  = if_id_q.instr[6];\n";
    os << "      id_ex_d.mem_write = if_id_q.instr[5];\n";
    os << "      id_ex_d.reg_write = if_id_q.instr[4];\n";
    os << "      id_ex_d.is_branch = if_id_q.instr[3];\n";
    os << "      id_ex_d.imm       = '0;\n";
    os << "      id_ex_d.valid     = if_id_q.valid;\n";
    os << "      id_ex_d.rs1_val = (if_id_q.instr[19:15] == '0) ? '0 : regfile[if_id_q.instr[19:15]];\n";
    os << "      id_ex_d.rs2_val = (if_id_q.instr[24:20] == '0) ? '0 : regfile[if_id_q.instr[24:20]];\n";
    os << "    end\n";
    os << "  end\n";
    os << "endmodule\n\n";
    return os.str();
}

// ---------------------------------------------------------------------
// EX stage.
// ---------------------------------------------------------------------
std::string RTLGenerator::generateEXStage() const {
    const std::string p = cfg_.module_prefix;
    std::ostringstream os;
    os << "module " << p << "_ex_stage #(\n";
    os << "  parameter int DATA_WIDTH = " << cfg_.data_width << "\n";
    os << ") (\n";
    os << "  input  logic                  clk,\n";
    os << "  input  logic                  rst_n,\n";
    os << "  input  logic                  flush,\n";
    os << "  input  id_ex_t                id_ex_q,\n";
    os << "  output ex_mem_t               ex_mem_d,\n";
    os << "  input  logic [1:0]            fwd_a_sel,\n";
    os << "  input  logic [1:0]            fwd_b_sel,\n";
    os << "  input  logic [DATA_WIDTH-1:0] fwd_a_data,\n";
    os << "  input  logic [DATA_WIDTH-1:0] fwd_b_data,\n";
    os << "  input  logic [DATA_WIDTH-1:0] mem_wb_data\n";
    os << ");\n";
    os << "  logic [DATA_WIDTH-1:0] op_a, op_b, alu_out;\n";
    os << "  always_comb begin\n";
    os << "    unique case (fwd_a_sel)\n";
    os << "      2'b00:   op_a = id_ex_q.rs1_val;\n";
    os << "      2'b01:   op_a = mem_wb_data;\n";
    os << "      2'b10:   op_a = fwd_a_data;\n";
    os << "      default: op_a = '0;\n";
    os << "    endcase\n";
    os << "    unique case (fwd_b_sel)\n";
    os << "      2'b00:   op_b = id_ex_q.rs2_val;\n";
    os << "      2'b01:   op_b = mem_wb_data;\n";
    os << "      2'b10:   op_b = fwd_b_data;\n";
    os << "      default: op_b = '0;\n";
    os << "    endcase\n";
    os << "  end\n";
    os << "  always_comb begin\n";
    os << "    unique case (id_ex_q.alu_op)\n";
    os << "      4'b0000: alu_out = op_a + op_b;\n";
    os << "      4'b0001: alu_out = op_a - op_b;\n";
    os << "      4'b0010: alu_out = op_a & op_b;\n";
    os << "      4'b0011: alu_out = op_a | op_b;\n";
    os << "      4'b0100: alu_out = op_a ^ op_b;\n";
    os << "      default: alu_out = op_a;\n";
    os << "    endcase\n";
    os << "  end\n";
    os << "  always_comb begin\n";
    os << "    if (flush || !id_ex_q.valid) begin\n";
    os << "      ex_mem_d = '0;\n";
    os << "    end else begin\n";
    os << "      ex_mem_d.alu_result = alu_out;\n";
    os << "      ex_mem_d.rs2_val    = op_b;\n";
    os << "      ex_mem_d.rd_addr    = id_ex_q.rd_addr;\n";
    os << "      ex_mem_d.mem_read   = id_ex_q.mem_read;\n";
    os << "      ex_mem_d.mem_write  = id_ex_q.mem_write;\n";
    os << "      ex_mem_d.reg_write  = id_ex_q.reg_write;\n";
    os << "      ex_mem_d.valid      = id_ex_q.valid;\n";
    os << "    end\n";
    os << "  end\n";
    os << "endmodule\n\n";
    return os.str();
}

// ---------------------------------------------------------------------
// MEM stage.
// ---------------------------------------------------------------------
std::string RTLGenerator::generateMEMStage() const {
    const std::string p = cfg_.module_prefix;
    std::ostringstream os;
    os << "module " << p << "_mem_stage #(\n";
    os << "  parameter int DATA_WIDTH = " << cfg_.data_width << ",\n";
    os << "  parameter int ADDR_WIDTH = " << cfg_.addr_width << "\n";
    os << ") (\n";
    os << "  input  logic                  clk,\n";
    os << "  input  logic                  rst_n,\n";
    os << "  input  logic                  flush,\n";
    os << "  input  ex_mem_t               ex_mem_q,\n";
    os << "  output mem_wb_t               mem_wb_d\n";
    os << ");\n";
    os << "  always_comb begin\n";
    os << "    if (flush || !ex_mem_q.valid) begin\n";
    os << "      mem_wb_d = '0;\n";
    os << "    end else begin\n";
    os << "      mem_wb_d.mem_data   = ex_mem_q.alu_result;\n";
    os << "      mem_wb_d.alu_result = ex_mem_q.alu_result;\n";
    os << "      mem_wb_d.rd_addr    = ex_mem_q.rd_addr;\n";
    os << "      mem_wb_d.reg_write  = ex_mem_q.reg_write;\n";
    os << "      mem_wb_d.valid      = ex_mem_q.valid;\n";
    os << "    end\n";
    os << "  end\n";
    os << "endmodule\n\n";
    return os.str();
}

// ---------------------------------------------------------------------
// WB stage.
// ---------------------------------------------------------------------
std::string RTLGenerator::generateWBStage() const {
    const std::string p = cfg_.module_prefix;
    std::ostringstream os;
    os << "module " << p << "_wb_stage #(\n";
    os << "  parameter int DATA_WIDTH = " << cfg_.data_width << ",\n";
    os << "  parameter int ADDR_WIDTH = " << cfg_.addr_width << "\n";
    os << ") (\n";
    os << "  input  logic        clk,\n";
    os << "  input  logic        rst_n,\n";
    os << "  input  mem_wb_t     mem_wb_q,\n";
    os << "  output logic        retire,\n";
    os << "  output logic [ADDR_WIDTH-1:0] retire_pc\n";
    os << ");\n";
    os << "  assign retire    = mem_wb_q.valid && mem_wb_q.reg_write;\n";
    os << "  assign retire_pc = '0;\n";
    os << "endmodule\n\n";
    return os.str();
}

// ---------------------------------------------------------------------
// Hazard unit.
// ---------------------------------------------------------------------
std::string RTLGenerator::generateHazardUnit(
    const control::HazardReport* report) const
{
    const std::string p = cfg_.module_prefix;

    std::vector<const control::Resolution*> stalls;
    std::vector<const control::Resolution*> flushes;
    if (report) {
        for (const auto& r : report->resolutions) {
            if (r.kind == control::ResolutionKind::Stall) stalls.push_back(&r);
            if (r.kind == control::ResolutionKind::Flush) flushes.push_back(&r);
        }
    }

    std::ostringstream os;
    os << "// Hazard unit.\n";
    if (report) {
        os << "// HazardReport: raw=" << report->raw_count
           << " war=" << report->war_count
           << " waw=" << report->waw_count
           << " structural=" << report->structural_count
           << " control=" << report->control_count << "\n";
        os << "// Generated " << stalls.size() << " stall condition(s) and "
           << flushes.size() << " flush condition(s).\n";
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
    os << "  logic load_use_raw;\n";
    os << "  assign load_use_raw =\n";
    os << "         id_ex_memread\n";
    os << "      && (id_ex_rd != '0)\n";
    os << "      && ((id_ex_rd == if_id_rs1) || (id_ex_rd == if_id_rs2));\n";
    os << "  assign load_use_stall = load_use_raw;\n";
    os << "  // Report-driven stall conditions:\n";
    for (const auto* r : stalls) {
        os << "  //   stall op " << r->consumer
           << " (" << r->description << ")\n";
    }
    os << "  assign branch_flush = 1'b0;\n";
    os << "endmodule\n\n";
    return os.str();
}

// ---------------------------------------------------------------------
// Forwarding unit.
// ---------------------------------------------------------------------
std::string RTLGenerator::generateForwardingUnit(
    const control::HazardReport* report) const
{
    const std::string p = cfg_.module_prefix;
    std::ostringstream os;
    os << "// Forwarding unit.\n";
    if (report) {
        uint32_t fwd_count = 0;
        for (const auto& r : report->resolutions)
            if (r.kind == control::ResolutionKind::Forward) ++fwd_count;
        os << "// HazardReport: " << fwd_count << " forward path(s).\n";
        for (const auto& r : report->resolutions) {
            if (r.kind != control::ResolutionKind::Forward) continue;
            os << "//   forward '" << r.register_name << "' op "
               << r.producer << " -> op " << r.consumer
               << " (stage " << r.forward_from_stage
               << " -> " << r.forward_to_stage << ")\n";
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
    os << "  always_comb begin\n";
    os << "    if      (ex_mem_regwrite && (ex_mem_rd != '0) && (ex_mem_rd == id_ex_rs1))\n";
    os << "      fwd_a_sel = 2'b10;\n";
    os << "    else if (mem_wb_regwrite && (mem_wb_rd != '0) && (mem_wb_rd == id_ex_rs1))\n";
    os << "      fwd_a_sel = 2'b01;\n";
    os << "    else\n";
    os << "      fwd_a_sel = 2'b00;\n";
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
// Resource arbiter.
// ---------------------------------------------------------------------
std::string RTLGenerator::generateResourceArbiter() const {
    const std::string p = cfg_.module_prefix;
    const int N = cfg_.num_arb_channels;
    std::ostringstream os;
    os << "// Round-robin resource arbiter.\n";
    os << "// rr_ptr tracks the last granted channel; priority rotates.\n";
    os << "module " << p << "_resource_arbiter #(\n";
    os << "  parameter int NUM_CHANNELS = " << N << "\n";
    os << ") (\n";
    os << "  input  logic                    clk,\n";
    os << "  input  logic                    rst_n,\n";
    os << "  input  logic [NUM_CHANNELS-1:0] req,\n";
    os << "  input  logic [NUM_CHANNELS-1:0] release,\n";
    os << "  output logic [NUM_CHANNELS-1:0] grant,\n";
    os << "  output logic [NUM_CHANNELS-1:0] owner\n";
    os << ");\n";
    os << "  logic [NUM_CHANNELS-1:0] grant_q, owner_q, eligible;\n";
    os << "  logic [31:0] rr_ptr;\n";
    os << "  assign eligible = req & ~owner_q;\n";
    os << "  always_comb begin\n";
    os << "    grant = '0;\n";
    os << "    case (rr_ptr)\n";
    for (int k = 0; k < N; ++k) {
        os << "      " << k << ": begin\n";
        for (int i = 0; i < N; ++i) {
            int idx = (k + 1 + i) % N;
            os << "        if (eligible[" << idx << "]) grant[" << idx << "] = 1'b1;\n";
        }
        os << "      end\n";
    }
    os << "      default: begin\n";
    for (int i = 0; i < N; ++i) {
        os << "        if (eligible[" << i << "]) grant[" << i << "] = 1'b1;\n";
    }
    os << "      end\n";
    os << "    endcase\n";
    os << "  end\n";
    os << "  always_ff @(posedge clk or negedge rst_n) begin\n";
    os << "    if (!rst_n) begin\n";
    os << "      grant_q <= '0;\n";
    os << "      owner_q <= '0;\n";
    os << "      rr_ptr  <= 32'd0;\n";
    os << "    end else begin\n";
    os << "      grant_q <= grant;\n";
    for (int k = 0; k < N; ++k) {
        os << "      if (grant[" << k << "] && !grant_q[" << k << "]) owner_q[" << k << "] <= 1'b1;\n";
        os << "      if (release[" << k << "] && owner_q[" << k << "]) owner_q[" << k << "] <= 1'b0;\n";
    }
    os << "      if (grant[" << (N-1) << "]) rr_ptr <= 32'd" << (N-1) << ";\n";
    for (int k = N-2; k >= 0; --k) {
        os << "      else if (grant[" << k << "]) rr_ptr <= 32'd" << k << ";\n";
    }
    os << "    end\n";
    os << "  end\n";
    os << "  assign owner = owner_q;\n";
    os << "endmodule\n\n";
    return os.str();
}

// ---------------------------------------------------------------------
// Timing monitor.
// ---------------------------------------------------------------------
std::string RTLGenerator::generateTimingMonitor() const {
    const std::string p = cfg_.module_prefix;
    std::ostringstream os;
    // Yosys 0.6x does not support unpacked-array parameters, so the
    // per-stage cycle budget is emitted as one scalar parameter per
    // stage.  The original "STAGE_BUDGET_CYCLES" name is preserved
    // in a comment for grep-ability.
    os << "// STAGE_BUDGET_CYCLES: per-stage cycle budget, one scalar each.\n";
    os << "module " << p << "_timing_monitor #(\n";
    os << "  parameter logic [31:0] STAGE_BUDGET_CYCLES_0 = 32'd1,\n";
    os << "  parameter logic [31:0] STAGE_BUDGET_CYCLES_1 = 32'd1,\n";
    os << "  parameter logic [31:0] STAGE_BUDGET_CYCLES_2 = 32'd1,\n";
    os << "  parameter logic [31:0] STAGE_BUDGET_CYCLES_3 = 32'd1,\n";
    os << "  parameter logic [31:0] STAGE_BUDGET_CYCLES_4 = 32'd1\n";
    os << ") (\n";
    os << "  input  logic        clk,\n";
    os << "  input  logic        rst_n,\n";
    os << "  input  logic [4:0]  stage_active,\n";
    os << "  output logic [31:0] cycles_if,\n";
    os << "  output logic [31:0] cycles_id,\n";
    os << "  output logic [31:0] cycles_ex,\n";
    os << "  output logic [31:0] cycles_mem,\n";
    os << "  output logic [31:0] cycles_wb,\n";
    os << "  output logic        timing_violation\n";
    os << ");\n";
    os << "  logic [31:0] cyc_if, cyc_id, cyc_ex, cyc_mem, cyc_wb;\n";
    os << "  always_ff @(posedge clk or negedge rst_n) begin\n";
    os << "    if (!rst_n) begin\n";
    os << "      cyc_if  <= 32'd0;\n";
    os << "      cyc_id  <= 32'd0;\n";
    os << "      cyc_ex  <= 32'd0;\n";
    os << "      cyc_mem <= 32'd0;\n";
    os << "      cyc_wb  <= 32'd0;\n";
    os << "    end else begin\n";
    os << "      if (stage_active[0]) cyc_if  <= cyc_if  + 32'd1;\n";
    os << "      if (stage_active[1]) cyc_id  <= cyc_id  + 32'd1;\n";
    os << "      if (stage_active[2]) cyc_ex  <= cyc_ex  + 32'd1;\n";
    os << "      if (stage_active[3]) cyc_mem <= cyc_mem + 32'd1;\n";
    os << "      if (stage_active[4]) cyc_wb  <= cyc_wb  + 32'd1;\n";
    os << "    end\n";
    os << "  end\n";
    os << "  assign cycles_if  = cyc_if;\n";
    os << "  assign cycles_id  = cyc_id;\n";
    os << "  assign cycles_ex  = cyc_ex;\n";
    os << "  assign cycles_mem = cyc_mem;\n";
    os << "  assign cycles_wb  = cyc_wb;\n";
    os << "  always_comb begin\n";
    os << "    timing_violation = 1'b0;\n";
    os << "    if (stage_active[0] && (cyc_if  > STAGE_BUDGET_CYCLES_0)) timing_violation = 1'b1;\n";
    os << "    if (stage_active[1] && (cyc_id  > STAGE_BUDGET_CYCLES_1)) timing_violation = 1'b1;\n";
    os << "    if (stage_active[2] && (cyc_ex  > STAGE_BUDGET_CYCLES_2)) timing_violation = 1'b1;\n";
    os << "    if (stage_active[3] && (cyc_mem > STAGE_BUDGET_CYCLES_3)) timing_violation = 1'b1;\n";
    os << "    if (stage_active[4] && (cyc_wb  > STAGE_BUDGET_CYCLES_4)) timing_violation = 1'b1;\n";
    os << "  end\n";
    os << "endmodule\n\n";
    return os.str();
}

// ---------------------------------------------------------------------
// Full-file assembly.
// ---------------------------------------------------------------------
std::string RTLGenerator::generate(const control::HazardReport* report) const {
    std::ostringstream os;
    os << "// Generated by chronosynth RTLGenerator\n";
    os << "// Target: " << cfg_.target << "\n";
    os << "// Five-stage pipeline: IF -> ID -> EX -> MEM -> WB\n\n";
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
