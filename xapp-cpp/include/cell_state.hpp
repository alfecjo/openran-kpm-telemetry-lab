#pragma once

#include <atomic>

namespace xapp {

inline std::atomic<double> g_cell_prb_dl_used{-1.0};
inline std::atomic<double> g_cell_prb_dl_avail{-1.0};
inline std::atomic<double> g_cell_prb_dl_pct{-1.0};

} // namespace xapp
