#include "bind_correction.h"
#include <cmath>
#include <cstring>

namespace ef::rig {
namespace {
using Basis=std::array<float,16>;
using Row=std::array<float,4>;
}

bool prepare_corrections(Component &part) {
    if (part.corrections.empty()) return true;
    if (part.corrections.size()!=part.remaps.size()) return false;
    for (auto &view:part.corrections) {
        if (!view.data) {
            if (view.original>=0 || view.offset || view.length) return false;
            continue;
        }
        if (view.data->image || view.data->mapped || view.data->stride!=sizeof(Row) ||
            view.size()!=size_t(part.count)*sizeof(Basis)) return false;
        view=view.copy();
        if (!view.data) return false;
        for (auto input=view.read();!input.empty();input=input.subspan(sizeof(Basis))) {
            Basis transform;
            std::memcpy(&transform,input.data(),sizeof(transform));
            for (float value:transform) if (!std::isfinite(value)) return false;
        }
    }
    return true;
}

// The importer has validated all output ranges and made a private writeable
// version. Finish that version before any consumer can record the palette.
void correct_bind(const Component &part,u32 lod,std::span<unsigned char> palette,
                  u32 firstRow,u32 poseRows,u32 poses) {
    if (part.corrections.empty() || !part.corrections[lod].data) return;
    const auto input=part.corrections[lod].read();
    for (u32 i=0;i<part.count;++i) {
        Basis transform;
        std::memcpy(&transform,input.data()+i*sizeof(Basis),sizeof(transform));
        for (u32 side=0;side<2;++side) if (poses&(1u<<side)) {
            const auto base=firstRow+side*poseRows+(part.offset+i)*3;
            for (u32 r=0;r<3;++r) {
                auto *bytes=palette.data()+(base+r)*sizeof(Row);
                Row row,result;
                std::memcpy(&row,bytes,sizeof(row));
                for (u32 k=0;k<4;++k) result[k]=row[0]*transform[k]+row[1]*transform[4+k]+
                                                 row[2]*transform[8+k]+row[3]*transform[12+k];
                std::memcpy(bytes,&result,sizeof(result));
            }
        }
    }
}
}
