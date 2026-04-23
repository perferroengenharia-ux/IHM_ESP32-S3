# Integracao da comunicacao no firmware legado

## Objetivo

Esta integracao adiciona ao firmware legado da IHM uma camada moderna de comunicacao com o aplicativo, preservando a logica local ja existente de:

- display e LEDs
- botoes fisicos
- menu de parametros
- controle de dreno, pre-molhamento, secagem e exaustao
- watchdog de comunicacao com o MI
- RS485/UART com o modulo inversor
- NVS dos parametros e historico local

O foco desta fase foi encaixar MQTT, servidor local HTTP/JSON, contratos padronizados, OTA, diagnosticos e agendamentos sem substituir a arquitetura funcional do legado.

## Estrategia adotada

Em vez de reescrever o firmware legado, a comunicacao nova foi portada como modulos adicionais e conectada ao legado por um adapter fino:

- `legacy_comm.*`
  - faz o bootstrap da camada nova sem interromper a inicializacao antiga
  - cria a task de telemetria/publicacao
  - nao usa `ESP_ERROR_CHECK` destrutivo no bootstrap da comunicacao
- `legacy_integration.*`
  - traduz o estado real do legado para os contratos do app
  - converte parametros `Pxx` em capacidades operacionais
  - recebe comandos do app e aciona a logica existente da IHM

Assim, o legado continua sendo a fonte de verdade da operacao local, e a camada nova apenas observa/publica/controla por interfaces adaptadas.

## Revisao critica aplicada depois da integracao

A integracao passou por uma revisao adicional focada em risco de regressao. Os ajustes finais foram:

- remocao da sobreposicao persistente de `readyState` na camada nova
  - antes, o estado online/offline podia mascarar o estado operacional real do legado
  - agora, o `readyState` vem do legado sempre que o dispositivo esta online
  - o estado `offline` continua sendo forçado apenas quando a comunicacao realmente nao esta disponivel
- serializacao do caminho de comandos
  - foi adicionado um mutex no despacho de comandos da IHM
  - isso reduz conflito entre botoes fisicos, console e comandos vindos do app
- consolidacao do indicador `wifi_lost`
  - o legado estava escrevendo esse estado em mais de um lugar
  - agora a indicacao local usa uma regra unica, evitando sobrescrita concorrente

## Modulos portados

Foram adicionados ao projeto legado os modulos de comunicacao:

- `app_config.*`
- `app_types.*`
- `app_state.*`
- `wifi_manager.*`
- `mqtt_manager.*`
- `local_server.*`
- `protocol.*`
- `protocol_topics.*`
- `protocol_json.*`
- `commands.*`
- `capabilities.*`
- `device_state.*`
- `schedules.*`
- `storage.*`
- `diagnostics.*`
- `ota.*`
- `certs.h`
- `log_tags.h`
- `legacy_comm.*`
- `legacy_integration.*`

## O que foi mantido no legado

Permaneceu no legado, sem substituicao estrutural:

- `ihm_app.*`
- `ihm_comm.*`
- `ihm_display.*`
- `ihm_io.*`
- `ihm_params.*`
- `ihm_state.*`
- `ihm_pins.*`

O RS485 real com o MI continua concentrado em `ihm_comm.*`.

## Como a integracao foi conectada

### 1. Inicializacao

O `ihm_app_start()` continua inicializando a IHM antiga. Ao final da subida das tasks locais, ele chama:

- `legacy_comm_start()`

Isso adiciona a pilha de comunicacao do app sem alterar a ordem principal de boot do legado.

### 2. Estado do dispositivo

O estado exposto ao app agora eh montado a partir do estado real do legado:

- `system_on`
- `motor_running`
- `output_frequency`
- `target_frequency`
- `bomba_on`
- `swing_on`
- `dreno_status`
- `water_shortage`
- `current_state`
- `current_error_code`

Os metadados de comunicacao ficam em `device_state.*`:

- online/offline
- modo de conexao
- ultimo status de comando
- ultimo erro de comunicacao/comando
- `lastSeen`

### 3. Capacidades operacionais

As capacidades publicadas ao app sao derivadas dos parametros do legado:

- `P20/P21` -> `fMinHz/fMaxHz`
- `P80` -> `drainMode`
- `P81` -> `swingAvailable`
- `P82` -> `pumpAvailable` e `pumpLogicMode`
- `P83/P84` -> tempos de dreno
- `P85` -> `waterSensorEnabled` e `waterSensorMode`
- `P30/P31/P32` -> pre-wet e dry panel
- `P12` -> `resumeMode`
- `P44` -> `autoResetMode`

Observacao importante:

- o contrato do app nao tinha um valor explicito para o modo manual do dreno legado (`P80=1`)
- por isso ele foi exportado como `hybrid` no contrato padronizado
- essa adaptacao esta documentada e pode ser refinada futuramente se o protocolo evoluir

### 4. Comandos do app

Os comandos remotos nao substituem a logica local. Eles acionam a mesma logica ja existente sempre que possivel:

- `power on/off`
- `set frequency`
- `set pump`
- `set swing`
- `run drain`
- `stop drain`

Exemplos:

- bomba usa `BTN_CLIMATIZAR` / `BTN_VENTILAR`
- swing usa `BTN_SWING`
- dreno usa `BTN_DRENO`
- liga/desliga usa a logica existente de `BTN_ONOFF`, com adaptacao minima para desligamento remoto em ciclos temporizados

Isso reduz risco de regressao, porque o comportamento continua ancorado nas regras antigas da IHM.

## Onde configurar

### Broker MQTT, deviceId e topicPrefix

Os defaults estao em:

- `include/app_config.h`

O carregamento em runtime fica em:

- `src/app_state.c`

Persistencia em NVS:

- namespace `config`
- `wifi_cfg`
- `mqtt_cfg`
- `local_cfg`

### Certificado CA

Edite:

- `include/certs.h`

Substitua o placeholder PEM pelo certificado real do broker MQTT e, se desejar, reutilize o mesmo CA para OTA HTTPS.

### Particoes OTA

O layout de particoes esta em:

- `partitions.csv`

E o projeto usa esse CSV em:

- `platformio.ini`

## Fluxo MQTT

Topicos centralizados em:

- `src/protocol_topics.c`

Padrao:

- `{topicPrefix}/{deviceId}/status`
- `{topicPrefix}/{deviceId}/state`
- `{topicPrefix}/{deviceId}/capabilities`
- `{topicPrefix}/{deviceId}/commands`
- `{topicPrefix}/{deviceId}/events`
- `{topicPrefix}/{deviceId}/errors`
- `{topicPrefix}/{deviceId}/schedules`

O firmware:

- publica `status/state`
- publica `capabilities`
- publica `events/errors`
- recebe `commands`
- recebe `schedules`

## Fluxo local Wi-Fi

Servidor HTTP local em:

- `src/local_server.c`

Rotas:

- `GET /api/v1/ping`
- `GET /api/v1/status`
- `GET /api/v1/state`
- `GET /api/v1/capabilities`
- `GET /api/v1/schedules`
- `GET /api/v1/diagnostics`
- `GET /api/v1/events`
- `GET /api/v1/errors`
- `POST /api/v1/commands`
- `POST /api/v1/schedules`
- `POST /api/v1/ota`

## Como testar

### 1. Build e gravação

No diretório do firmware legado:

```powershell
pio run
pio run -t upload
pio device monitor
```

### 2. Teste local HTTP

Com a IHM em AP local ou STA na rede:

- consulte `GET /api/v1/ping`
- consulte `GET /api/v1/status`
- envie um `POST /api/v1/commands`

### 3. Teste MQTT

- configure broker, `deviceId` e `topicPrefix`
- conecte a IHM ao Wi-Fi STA
- publique comando no topico `.../commands`
- acompanhe `.../status`, `.../state`, `.../events` e `.../errors`

### 4. Teste da indicacao local

O indicador de `wifi_lost` do legado agora tambem considera a nova camada de comunicacao. O `sim_task` continua aceitando a simulacao antiga (`SIMWL1/SIMWL0`), mas passou a refletir indisponibilidade real de comunicacao quando aplicavel.

## Pendencias e cuidados

### 1. Configuracao remota de Wi-Fi/MQTT

Esta base ja possui armazenamento e runtime para Wi-Fi/MQTT, mas ainda nao foi adicionada uma API completa de provisionamento/configuracao remota no firmware legado.

Ou seja:

- leitura e uso de configuracoes existem
- persistencia existe
- mas o fluxo completo de escrita remota dessas configuracoes ainda depende de evolucao futura

### 2. Agendamentos dependem de hora valida

O modulo de agendamentos foi integrado, mas o disparo correto depende de tempo do sistema coerente. Se o firmware ainda nao receber hora valida por RTC/SNTP/outro mecanismo, os schedules ficam estruturados, persistidos e acessiveis, mas a execucao pode nao ocorrer no horario esperado.

### 3. OTA depende de particoes e certificado corretos

Para OTA funcionar de verdade:

- o layout de particoes precisa permanecer compativel
- o CA em `certs.h` precisa ser real
- a URL OTA precisa ser HTTPS valida

### 4. RS485 continua no legado

A comunicacao com o MI nao foi reescrita. O que ja existia em `ihm_comm.*` foi preservado. A camada nova conversa com a logica local da IHM, e a IHM continua intermediando o MI como antes.

## Arquivos para estudar primeiro

- `src/ihm_app.c`
- `src/ihm_comm.c`
- `src/legacy_comm.c`
- `src/legacy_integration.c`
- `src/protocol.c`
- `src/protocol_json.c`
- `src/mqtt_manager.c`
- `src/local_server.c`
- `src/app_state.c`
- `src/device_state.c`
- `src/commands.c`
