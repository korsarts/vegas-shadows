// fxcw: substituto mínimo do fxc.exe sobre o d3dcompiler_47.dll (roda no Wine).
//   fxcw /T ps_3_0 /E Main [/D NOME[=VAL]]... [/Od|/O0../O3] [/Fc lista.asm] /Fo saida.pso arquivo.hlsl
//   fxcw /dumpbin arquivo.pso        -> disassembly no stdout
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <d3dcompiler.h>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

static std::wstring Widen(const char* s) {
	int n = MultiByteToWideChar(CP_UTF8, 0, s, -1, nullptr, 0);
	std::wstring w(n ? n - 1 : 0, L'\0');
	if (n) MultiByteToWideChar(CP_UTF8, 0, s, -1, w.data(), n);
	return w;
}

static bool WriteFileAll(const char* path, const void* data, size_t size) {
	FILE* f = fopen(path, "wb");
	if (!f) { fprintf(stderr, "fxcw: não consegui abrir %s para escrita\n", path); return false; }
	bool ok = fwrite(data, 1, size, f) == size;
	fclose(f);
	return ok;
}

static int Disassemble(const void* data, size_t size, FILE* out) {
	ID3DBlob* pText = nullptr;
	HRESULT hr = D3DDisassemble(data, size, 0, nullptr, &pText);
	if (FAILED(hr)) { fprintf(stderr, "fxcw: D3DDisassemble falhou (0x%08lx)\n", hr); return 1; }
	fwrite(pText->GetBufferPointer(), 1, strlen((const char*)pText->GetBufferPointer()), out);
	pText->Release();
	return 0;
}

int main(int argc, char** argv) {
	const char *profile = nullptr, *entry = "main", *out = nullptr, *listing = nullptr, *input = nullptr, *dump = nullptr;
	UINT flags = D3DCOMPILE_OPTIMIZATION_LEVEL1; // padrão do fxc
	std::vector<std::string> defs;

	for (int i = 1; i < argc; i++) {
		const char* a = argv[i];
		auto next = [&]() -> const char* { return (i + 1 < argc) ? argv[++i] : nullptr; };
		if (a[0] == '/' || a[0] == '-') {
			const char* o = a + 1;
			if (!strcmp(o, "T")) profile = next();
			else if (!strcmp(o, "E")) entry = next();
			else if (!strcmp(o, "Fo")) out = next();
			else if (!strcmp(o, "Fc")) listing = next();
			else if (!strcmp(o, "D")) { const char* d = next(); if (d) defs.push_back(d); }
			else if (!strncmp(o, "D", 1) && o[1]) defs.push_back(o + 1);
			else if (!strcmp(o, "Od")) flags |= D3DCOMPILE_SKIP_OPTIMIZATION;
			else if (!strcmp(o, "O0")) flags = (flags & ~D3DCOMPILE_OPTIMIZATION_LEVEL3) | D3DCOMPILE_OPTIMIZATION_LEVEL0;
			else if (!strcmp(o, "O1")) flags = (flags & ~D3DCOMPILE_OPTIMIZATION_LEVEL3) | D3DCOMPILE_OPTIMIZATION_LEVEL1;
			else if (!strcmp(o, "O2")) flags = (flags & ~D3DCOMPILE_OPTIMIZATION_LEVEL3) | D3DCOMPILE_OPTIMIZATION_LEVEL2;
			else if (!strcmp(o, "O3")) flags = (flags & ~D3DCOMPILE_OPTIMIZATION_LEVEL3) | D3DCOMPILE_OPTIMIZATION_LEVEL3;
			else if (!strcmp(o, "Zi")) flags |= D3DCOMPILE_DEBUG;
			else if (!strcmp(o, "WX")) flags |= D3DCOMPILE_WARNINGS_ARE_ERRORS;
			else if (!strcmp(o, "nologo")) {}
			else if (!strcmp(o, "dumpbin")) dump = next();
			else { fprintf(stderr, "fxcw: opção desconhecida %s\n", a); return 2; }
		}
		else input = a;
	}

	if (dump) {
		FILE* f = fopen(dump, "rb");
		if (!f) { fprintf(stderr, "fxcw: não consegui abrir %s\n", dump); return 1; }
		std::vector<char> buf;
		char tmp[65536]; size_t n;
		while ((n = fread(tmp, 1, sizeof tmp, f)) > 0) buf.insert(buf.end(), tmp, tmp + n);
		fclose(f);
		return Disassemble(buf.data(), buf.size(), stdout);
	}

	if (!profile || !input || !out) {
		fprintf(stderr, "uso: fxcw /T perfil /E entrada [/D X=1] [/O3] [/Fc lista] /Fo saida arquivo.hlsl\n"
		                "     fxcw /dumpbin arquivo.pso\n");
		return 2;
	}

	// "/D X=1" -> {X, 1}
	std::vector<std::string> names, values;
	for (auto& d : defs) {
		size_t eq = d.find('=');
		names.push_back(d.substr(0, eq));
		values.push_back(eq == std::string::npos ? "1" : d.substr(eq + 1));
	}
	std::vector<D3D_SHADER_MACRO> macros;
	for (size_t i = 0; i < names.size(); i++) macros.push_back({ names[i].c_str(), values[i].c_str() });
	macros.push_back({ nullptr, nullptr });

	ID3DBlob *pCode = nullptr, *pErr = nullptr;
	HRESULT hr = D3DCompileFromFile(Widen(input).c_str(), macros.data(), D3D_COMPILE_STANDARD_FILE_INCLUDE,
	                                entry, profile, flags, 0, &pCode, &pErr);
	if (pErr) { fputs((const char*)pErr->GetBufferPointer(), stderr); pErr->Release(); }
	if (FAILED(hr) || !pCode) { fprintf(stderr, "fxcw: falha ao compilar %s (0x%08lx)\n", input, hr); return 1; }

	bool ok = WriteFileAll(out, pCode->GetBufferPointer(), pCode->GetBufferSize());
	if (ok && listing) {
		FILE* f = fopen(listing, "w");
		if (f) { Disassemble(pCode->GetBufferPointer(), pCode->GetBufferSize(), f); fclose(f); }
	}
	pCode->Release();
	return ok ? 0 : 1;
}
