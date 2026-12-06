# Fase 0 — Ambiente e esqueleto (2026-12-02 → 2026-12-03)

- Toolchain clang-cl + xwin + CMake/Ninja no Fedora, e fxc no Wine (D3).
- Marco de validação: o Depth Resolve recompilado e testado no jogo.
- DLL vazia testada: dependências, conflito com o VS e DR desatualizado.
- Sem testes numerados.

Decisões em [../DECISOES.md](../DECISOES.md). Mudanças no plano em [mudancas-no-plano.md](mudancas-no-plano.md).

<!-- Abaixo: texto original do antigo VegasShadows-Progresso.md, sem alteração. -->

### Fase 0 — Ambiente e esqueleto (2026-12-02 → 2026-12-03)
Commits: `3f26328` (plano rev. 4, fetch-deps, código do DR e do VPAO), `c9fe5ed` (toolchain e rebuild do DR), `69164d0` (fxcw), `b092f28` (esqueleto), `7403e3a`, `f37843d` (hashes reescritos no D37; dois commits que só tocavam o `deploy.sh` e o plano saíram do histórico).

- **Toolchain no Fedora:** clang-cl 23 + lld-link + xwin 0.10 (SDK do Windows + CRT x86) + CMake/Ninja (`VegasShadows/cmake/clang-cl-xwin.cmake`, `tools/build.sh`).
- **Shaders:** `tools/fxc.sh` roda o `fxcw.exe` (fxc mínimo) no Wine com o `d3dcompiler_47.dll` nativo x86. O `DOF.hlsl` do DR saiu **byte a byte igual** ao `ISDOF.vso/.pso` publicados.
- **Marco de validação: Depth Resolve recompilado** (`tools/build-dr`), com os mesmos exports e imports do original. Funcionou no jogo (log idêntico, sem crash). O original foi restaurado depois. O que o clang-cl exigiu:
  - include forçado `/FIshared/Defines.hpp` (o vcxproj usa `defines.hpp`);
  - header de encaminhamento `cmake/casefix/NiShaderDeclaration.hpp` (o arquivo é `NIShaderDeclaration.hpp`);
  - `/Zc:twoPhase-` (`BSString.hpp` usa `c_str` inexistente num template não instanciado);
  - `-Wno-invalid-token-paste` (a macro `NiNewRTTI` faz `Classe##::`);
  - patch de 1 linha no DR: `__restrict` na definição de `BSShaderAccumulator::RenderBatches` (`tools/build-dr/patches/`). Se `BSShaderAccumulator.cpp` for compilado a partir de `external/`, aplicar o mesmo patch;
  - uniões anônimas e `#pragma optimize("y")`: sem problema;
  - D3DX: `d3dx9.lib` do NuGet (o DR chama `D3DXMatrixInverse` e `D3DXSaveTextureToFile`).
- O plano B (VM com VS2022) não foi necessário.
- **DLL vazia** (`VegasShadows/src/Main.cpp`) testada no jogo:
  - caso normal: encontra SL 140 e DR 131, resolve `PrependPostDepthEffect`/`CreateVertexShader`/`CreatePixelShader`, recebe PostLoad e DeferredInit;
  - com `VegasShaders.dll` (DLL falsa em `tests/fake_vs`): se desativa ("reported as incompatible during load");
  - DR abaixo do mínimo (build de teste `-DVS_TEST_MIN_DR=999`): MessageBox, plugin desativado e o jogo continua.
- **Descoberto:** o Amethyst só reescaneia um mod quando o mtime das pastas muda. O `tools/deploy.sh` toca as pastas; arquivos novos ainda exigem um deploy no Amethyst.
