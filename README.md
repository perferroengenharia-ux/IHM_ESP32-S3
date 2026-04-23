# IHM AXON modularizado (ESP32-S3-WROOM-1)

Baseado no arquivo monolítico `main_ihm_unificado_v3_fix27.c`.

## Módulos
- `ihm_pins.*`: pinout do ESP32-S3
- `ihm_state.*`: estado global compartilhado
- `ihm_params.*`: parâmetros, NVS e coerência
- `ihm_display.*`: display 7 segmentos e LEDs
- `ihm_comm.*`: RS485, parser e watchdog
- `ihm_io.*`: botões físicos e console
- `ihm_app.*`: lógica principal de operação
- `main.c`: apenas chama `ihm_app_start()`

## Observações
- Pinout migrado para ESP32-S3-WROOM-1 / DevKitC-1.
- GPIO0, 3, 45 e 46 foram evitados por serem strapping pins.
- GPIO26..32 foram evitados por normalmente estarem ligados à flash/PSRAM.
- GPIO19/20 foram deixados livres para preservar USB-Serial-JTAG.

Revise os últimos ajustes da sua versão final antes de usar em produção, porque esta refatoração foi feita a partir da versão monolítica disponível no container.


## Observação importante

Esta modularização foi gerada a partir do arquivo monolítico disponível no ambiente (`main_ihm_unificado_v3_fix27.c`). Se a sua versão final local tiver ajustes adicionais posteriores, faça o merge desses detalhes comportamentais sobre esta estrutura modular.
