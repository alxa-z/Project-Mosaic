# Project Mosaic

Project Mosaic je Vulkan renderer za učenje low-level grafičkog programiranja i eksplicitnog upravljanja GPU resursima. Trenutna aplikacija prikazuje RGB trougao sa interpolacijom boja preko tamnoplave pozadine. Primarno razvojno okruženje je CachyOS sa Hyprland-om i Wayland-om. Izvori i preseti su zajednički za Linux distribucije koje obezbeđuju potrebne pakete.

Vertex buffer trougla se jednom puni pri inicijalizaciji, preko privremenog staging buffera i grafičkog reda. Iscrtavanje zatim koristi device-local memoriju i istu ručku buffera pri ponovnom kreiranju swapchaina.

## Zavisnosti na CachyOS-u

Instaliraj sistemske pakete na ažuriranom CachyOS-u. Komanda uključuje Vulkan validation sloj koji Debug podrazumevano koristi.

```bash
sudo pacman -S --needed git gcc binutils cmake ninja glfw vulkan-headers vulkan-icd-loader shaderc spirv-tools vulkan-validation-layers
```

Potreban je Vulkan ICD za fizički GPU, usklađen sa instaliranim drajverom. Ako taj paket nedostaje, pokreni komandu za svoj drajver. NVIDIA korisnički paket mora odgovarati instaliranom kernel modulu. [CachyOS vodič za drajvere](https://wiki.cachyos.org/features/chwd/chwd/).

- AMD Mesa — `sudo pacman -S --needed vulkan-radeon`
- Intel Mesa — `sudo pacman -S --needed vulkan-intel`
- NVIDIA — `sudo pacman -S --needed nvidia-utils`

Opcioni razvojni alati. Paket `clang` sadrži `clangd`, `clang-format` i `clang-tidy`. `grim` i `slurp` služe za opciono snimanje prozora na Hyprland-u.

```bash
sudo pacman -S --needed gdb vulkan-tools renderdoc valgrind clang
sudo pacman -S --needed grim slurp
```

CMake i CTest zahtevaju **3.25+**, GLFW **3.4+**, a Vulkan C i Vulkan-Hpp headeri **1.4.357+**. GNU kompajler i `libstdc++` moraju podržati korišćene C++20 mogućnosti. GCC 11+ je razvojna osnova za C++20. Vulkan runtime koristi API **1.0** uz WSI i `VK_KHR_swapchain`.

## Kloniranje, build i pokretanje

Sve komande izvršavaj iz korena repozitorijuma, u terminalu unutar grafičke sesije za korake koji otvaraju prozor.

```bash
git clone https://github.com/alxa-z/Project-Mosaic.git
cd Project-Mosaic

cmake --preset linux-gcc-debug
cmake --build --preset linux-gcc-debug
ctest --preset linux-gcc-debug
./build/linux-gcc-debug/Project-Mosaic

cmake --preset linux-gcc-release
cmake --build --preset linux-gcc-release
ctest --preset linux-gcc-release
./build/linux-gcc-release/Project-Mosaic
```

Debug ima debug simbole i podrazumevano uključuje Vulkan API i synchronization validation. Release koristi optimizacije i podrazumevano gasi Vulkan validaciju. `--validation` i `--no-validation` menjaju taj izbor pri pokretanju. Za pregled komandâ i izvršnih zavisnosti koristi sledeće.

```bash
cmake --build --preset linux-gcc-debug --verbose
g++ -print-prog-name=ld.bfd
ldd ./build/linux-gcc-debug/Project-Mosaic
vulkaninfo --summary
```

Ponovno pokretanje build komande koristi postojeće objekte. Kada se promeni GLSL ili njegov include, Ninja ponovo izvršava `glslc`, `spirv-val` i generisanje C++ headera za taj shader, pa obnavlja zavisne C++ objekte i izvršni fajl. CMake piše SPIR-V, headere, cache, Ninja fajlove i `compile_commands.json` unutar odgovarajućeg `build/<preset>/`.

## Testiranje i Vulkan validacija

Standardni CTest pokreće CPU testove `ownership`, `memory` i `buffer` i oba SPIR-V validatora. Test `buffer` pokriva i provere regiona transfera, snimljene komande i barijeru, flush i redosled oslobađanja pri greškama. Za build bez GLFW aplikacije može se konfigurisati `MOSAIC_BUILD_APP=OFF` u zasebnom build direktorijumu. GPU testovi su opcioni i zahtevaju GLFW, fizički GPU, grafičku sesiju i Vulkan validation sloj.

```bash
cmake --preset linux-gcc-debug -DMOSAIC_ENABLE_GPU_TESTS=ON
cmake --build --preset linux-gcc-debug
ctest --preset linux-gcc-debug -V -L gpu --output-log build/linux-gcc-debug/gpu-validation.log
ctest --preset linux-gcc-debug -R '^gpu\.startup_shutdown$' --repeat until-fail:3

cmake --preset linux-gcc-release -DMOSAIC_ENABLE_GPU_TESTS=ON
cmake --build --preset linux-gcc-release
ctest --preset linux-gcc-release -V -L gpu --output-log build/linux-gcc-release/gpu-validation.log
```

GLFW bira backend grafičke sesije iz onih koje sistemski GLFW paket podržava. Za zasebnu XWayland proveru iz Wayland sesije koja ima `DISPLAY` i dostupan XWayland pokreni sledeće.

```bash
XDG_SESSION_TYPE=x11 ctest --preset linux-gcc-debug -V -L gpu --output-log build/linux-gcc-debug/gpu-x11-validation.log
```

`gpu.startup_shutdown` proverava delimičnu Vulkan inicijalizaciju, prezentaciju, pauzu pri nultom extent-u i ponovno kreiranje swapchaina. `gpu.resize` proverava ponovno kreiranje swapchaina pri promeni veličine. Na Wayland-u compositor može odbiti programsku promenu geometrije. U tom slučaju CTest prikazuje preskočen test. `gpu.minimize_restore` pokreće programsku ikonifikaciju i vraćanje pod X11 window managerom koji pruža te operacije. Na Wayland-u proveri ponašanje ručno preko compositora u meri u kojoj podržava minimize/restore, kao i oporavak posle promene veličine i vraćanja fokusa. [GLFW Wayland ograničenja](https://www.glfw.org/docs/3.4/group__window.html).

`gpu.memory` proverava heapove i tipove izabranog GPU-a i ponavlja eksplicitnu alokaciju i oslobađanje memorije na osnovu zahteva privremenog buffera.

Za proveru resursa na CPU strani pokreni Valgrind nad testom vlasništva.

```bash
valgrind --leak-check=full --show-leak-kinds=all --errors-for-leak-kinds=definite,indirect --error-exitcode=1 ./build/linux-gcc-debug/mosaic_ownership_tests
```

## GDB, RenderDoc i dokaz pokretanja

```bash
gdb --args ./build/linux-gcc-debug/Project-Mosaic --validation
```

```gdb
break mosaic::VulkanContext::drawFrame
run
backtrace
continue
```

Za snimak frejma otvori RenderDoc sa `qrenderdoc`. U **Launch Application** izaberi `build/linux-gcc-debug/Project-Mosaic` iz svog klona, pokreni program i snimi frejm pomoću **F12**. U **Event Browser** izaberi draw od tri verteksa. U **Mesh Viewer** proveri poziciju i RGB boju za svaki verteks iz buffera na bindingu 0. U **Texture Viewer** proveri color attachment. U uglovima je jednolična tamnoplava pozadina, blizu temena preovlađuju crvena, zelena i plava, a u unutrašnjosti se kanali glatko mešaju. U event-u početka render pass-a očekivana linearna clear vrednost je `(0.02, 0.04, 0.10, 1.0)`. Na sRGB attachmentu kodirane vrednosti piksela se razlikuju od linearnih. Sačuvaj capture ili eksport piksela unutar build direktorijuma. [RenderDoc](https://github.com/baldurk/renderdoc).

Za odvojenu proveru bez capture sloja zabeleži log. U drugom terminalu, dok je prozor vidljiv, možeš sačuvati i screenshot selekcijom prozora preko `slurp`.

```bash
./build/linux-gcc-debug/Project-Mosaic --validation > build/linux-gcc-debug/renderer-validation.log 2>&1
```

```bash
grim -g "$(slurp)" build/linux-gcc-debug/triangle.png
```

## Rad u editoru

- **Terminal** koristi iste `cmake`, `ctest`, izvršni fajl i `gdb` iz prethodnih odeljaka.
- **Neovim** pokreni sa `nvim .` iz korena. Posle Debug builda poveži CMake bazu komandi sa korenom pomoću komande ispod ili u postojećem clangd klijentu podesi `--compile-commands-dir=build/linux-gcc-debug`. Nakon pokretanja clangd dobija include putanje, generisane headere, Vulkan-Hpp makroe i C++20 opcije iz stvarnih GNU komandi. Time omogućava dopunu koda, dijagnostiku, definicije, reference i preimenovanje simbola. [Clangd i compilation database](https://clangd.llvm.org/installation.html).
- **CLion** otvori korenski direktorijum kao CMake projekat. U **Toolchains** izaberi **System** uz G++, Ninja, CMake i GDB. Uključi uvezeni profil `linux-gcc-debug` ili `linux-gcc-release` i izaberi target `Project-Mosaic`. Test komande možeš pokrenuti iz ugrađenog terminala. [CLion CMake preseti](https://www.jetbrains.com/help/clion/cmake-presets.html).
- **VS Code** otvori korenski direktorijum. Uz opcioni CMake Tools izaberi **CMake: Select Configure Preset**, pa **CMake: Select Build Preset** i **CMake: Build**. Za C++ navigaciju možeš koristiti opcioni clangd dodatak sa istom bazom komandi. Integrisani terminal koristi iste komande za pokretanje i testove. [VS Code CMake Tools](https://code.visualstudio.com/docs/cpp/cmake-linux).

```bash
ln -s build/linux-gcc-debug/compile_commands.json compile_commands.json
clangd --check=src/vulkan/Pipeline.cpp --compile-commands-dir=build/linux-gcc-debug --query-driver=/usr/bin/g++
nvim .
```

Za Neovim 0.11+ sa ugrađenim LSP klijentom, primer podešavanja u sopstvenoj lokalnoj konfiguraciji. Ako već koristiš clangd, dovoljna je postojeća LSP konfiguracija sa bazom komandi ovog projekta.

```lua
vim.lsp.config('clangd', {
  cmd = { 'clangd', '--background-index', '--query-driver=/usr/bin/g++' },
  filetypes = { 'c', 'cpp' },
  root_markers = { 'compile_commands.json', '.git' },
})
vim.lsp.enable('clangd')
```

Dok je C++ buffer otvoren, `Ctrl-X Ctrl-O` pokreće ugrađenu dopunu, `gd` možeš mapirati na `vim.lsp.buf.definition`, a reference i preimenovanje pozvati kroz `vim.lsp.buf.references()` i `vim.lsp.buf.rename()`. Ako baza komandi prikazuje G++ na drugoj putanji, prosledi tu putanju lokalnom `--query-driver` argumentu.

## Struktura

| Putanja | Namena |
| --- | --- |
| `CMakeLists.txt`, `CMakePresets.json` | Build graf, zavisnosti, dva GNU profila i registracija testova. |
| `cmake/EmbedSpirv.cmake` | Generiše poravnate C++ nizove iz validiranog SPIR-V-a. |
| `shaders/` | GLSL izvori vertex i fragment shadera za trougao. |
| `src/` | Ulazna tačka, GLFW prozor i aplikaciona petlja. |
| `src/vulkan/` | Eksplicitan dispatch, inicijalizacija i ownership, swapchain, pipeline i sinhronizacija. |
| `tests/` | CPU testovi vlasništva i opcioni GLFW/Vulkan GPU scenariji. |
| `build/` | Lokalni generisani fajlovi odvojeni po presetu i izuzeti iz Git-a. |
