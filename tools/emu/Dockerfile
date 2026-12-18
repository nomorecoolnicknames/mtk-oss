# Everything run32 and the tests need besides the Android tree and your phone's files.
FROM debian:trixie-slim
RUN apt-get update && apt-get install -y --no-install-recommends \
        qemu-user python3 python3-pyelftools python3-capstone binutils-arm-linux-gnueabihf \
        diffutils file strace && rm -rf /var/lib/apt/lists/*
