SDK="${SDK:-$(ls -d "$HOME"/VulkanSDK/*/macOS | tail -1)}"

prepare() {
  local folder="$1"
  shift
  mkdir -p "$folder"
  cmake -G Ninja -B "$folder" -DCMAKE_C_COMPILER_LAUNCHER=ccache -DCMAKE_CXX_COMPILER_LAUNCHER=ccache "$@" > "$folder.log"
}
build() { nice -n 10 ninja -C "$1" -j "${JOBS:-5}" "$2" | tail -1; }

build_library() {
  prepare out/shader -S base/third_party/gcn-recompiler -DGCN_BUILD_TOOLS=OFF -DGCN_SPIRV_CROSS_DIR="$SDK/include/spirv_cross"
  build out/shader gcn_recompiler
  touch out/shader/libgcn_recompiler.a
}
library_is_new() {
  local library=out/shader/libgcn_recompiler.a
  [ -f "$library" ] && [ -z "$(find base/third_party/gcn-recompiler -type f -newer "$library" -print -quit)" ]
}
