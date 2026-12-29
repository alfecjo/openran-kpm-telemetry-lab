#pragma once

namespace xapp {

// Descobre os nos E2 conectados, seleciona o O-DU com suporte a E2SM-RC Style 2
// e registra as assinaturas E2SM-KPM ativas. Retorna false se nenhum no E2
// estiver conectado.
bool discover_and_subscribe_e2();

} // namespace xapp
