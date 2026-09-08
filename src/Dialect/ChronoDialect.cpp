#include "chronosynth/Dialect/ChronoDialect.h"

namespace chronosynth {

ChronoDialect::ChronoDialect(mlir::MLIRContext *context)
    : mlir::Dialect("chrono", context, mlir::TypeID::get<ChronoDialect>()) {
    addOperations<
        PrepareXOp,
        PrepareZOp,
        CXSweepOp,
        MeasureOp,
        SendOp,
        ExpectOp,
        XAGXorOp,
        XAGAndOp,
        ParallelOp
    >();
}

} // namespace chronosynth
