#include "rhi/cmd_list.hpp"

namespace burhan::rhi {

bool PipelineState::operator==(const PipelineState& other) const {
    return depthTest == other.depthTest && depthWrite == other.depthWrite &&
           depthCompare == other.depthCompare && blend == other.blend &&
           blendSrc == other.blendSrc && blendDst == other.blendDst && cull == other.cull &&
           polygonOffset == other.polygonOffset &&
           polygonOffsetFactor == other.polygonOffsetFactor &&
           polygonOffsetUnits == other.polygonOffsetUnits;
}

}  // namespace burhan::rhi
