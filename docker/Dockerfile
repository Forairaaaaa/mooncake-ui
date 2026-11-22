FROM espressif/idf:v5.4

RUN apt-get update \
    && apt-get install -y --no-install-recommends clang-format ninja-build python3-venv \
    && rm -rf /var/lib/apt/lists/*

RUN python3 -m venv /opt/pio-venv \
    && /opt/pio-venv/bin/python -m pip install --no-cache-dir platformio \
    && ln -s /opt/pio-venv/bin/pio /usr/local/bin/pio \
    && ln -s /opt/pio-venv/bin/platformio /usr/local/bin/platformio

ENV PLATFORMIO_CORE_DIR=/root/.platformio
ENV IDF_COMPONENT_CACHE_PATH=/root/.cache/esp-idf-components

WORKDIR /workspace
