#pragma once
// Captura de estouro de pilha (0.1.12, diagnóstico). No Wine/Proton um EXCEPTION_STACK_OVERFLOW deixa os handlers
// sem pilha: o CrashLogger não escreve nada e o processo fica pendurado sem janela (35º teste). Um handler
// vetorizado congela a thread que estourou e uma thread vigia, com pilha própria, escreve a pilha dela em
// logs\VegasShadows_pilha.log (cadeia de EBP, endereços de código e histograma, como módulo+RVA) e encerra o
// processo. Outras exceções seguem adiante intactas (CrashLogger).

namespace StackGuard {

// No NVSEPlugin_Load. Idempotente.
void Install();

} // namespace StackGuard
