FROM devkitpro/devkita64:20260219

ARG LLVM=19
ARG JOBS=6
ARG SPIRV_CROSS_TAG=vulkan-sdk-1.4.363.0

RUN apt-get update && apt-get install -y --no-install-recommends \
      bc ca-certificates ccache cmake curl ffmpeg git gnupg liblz4-dev ninja-build python3-venv rsync \
 && curl -fsSL https://apt.llvm.org/llvm-snapshot.gpg.key | gpg --dearmor -o /usr/share/keyrings/llvm.gpg \
 && echo "deb [signed-by=/usr/share/keyrings/llvm.gpg] http://apt.llvm.org/bookworm/ llvm-toolchain-bookworm-${LLVM} main" \
      > /etc/apt/sources.list.d/llvm.list \
 && apt-get update && apt-get install -y --no-install-recommends \
      clang-${LLVM} libc++-${LLVM}-dev libc++abi-${LLVM}-dev \
 && rm -rf /var/lib/apt/lists/* \
 && ln -s /usr/bin/clang-${LLVM} /usr/local/bin/clang && ln -s /usr/bin/clang++-${LLVM} /usr/local/bin/clang++

RUN mkdir -p /opt/lz4/include /opt/lz4/lib \
 && cp /usr/include/lz4.h /usr/include/lz4hc.h /opt/lz4/include/ \
 && cp /usr/lib/*-linux-gnu/liblz4.a /opt/lz4/lib/ \
 && cp -L /usr/lib/*-linux-gnu/liblz4.so.1 /opt/lz4/lib/liblz4.so

RUN python3 -m venv /opt/venv \
 && /opt/venv/bin/pip install --no-cache-dir iced-x86==1.22.0 cryptography pillow

RUN set -eux; git clone --depth 1 --branch "$SPIRV_CROSS_TAG" https://github.com/KhronosGroup/SPIRV-Cross.git /tmp/spirv-cross; \
    cmake -S /tmp/spirv-cross -B /tmp/spirv-cross/build -G Ninja -DCMAKE_BUILD_TYPE=Release \
      -DCMAKE_C_COMPILER=clang -DCMAKE_CXX_COMPILER=clang++ -DCMAKE_CXX_FLAGS="-stdlib=libc++ -fsigned-char" \
      -DCMAKE_INSTALL_PREFIX=/opt/spirv-cross -DCMAKE_INSTALL_LIBDIR=lib \
      -DSPIRV_CROSS_STATIC=ON -DSPIRV_CROSS_SHARED=OFF -DSPIRV_CROSS_CLI=OFF -DSPIRV_CROSS_ENABLE_TESTS=OFF \
      -DSPIRV_CROSS_ENABLE_C_API=OFF; \
    ninja -C /tmp/spirv-cross/build -j "$JOBS" install; \
    rm -rf /tmp/spirv-cross; \
    test -f /opt/spirv-cross/include/spirv_cross/spirv_msl.hpp; test -f /opt/spirv-cross/lib/libspirv-cross-msl.a

RUN git clone https://github.com/switchbrew/nx-hbloader.git /opt/nx-hbloader

ENV PATH=/opt/venv/bin:$PATH
WORKDIR /work
ENTRYPOINT ["bash", "/src/tools/docker/build.sh"]
