/*
  Neuronio analogico jogando Flappy Bird - Arduino Leonardo
  ---------------------------------------------------------
  O navegador manda a altura do passaro e do proximo vao a cada quadro.
  O Arduino transforma isso em PWM de ~15,6 kHz nas tres sinapses,
  conta os spikes do neuronio no D7 e avisa o navegador ("F") para bater asa.
  Quando o passaro morre, o navegador manda a causa e o Arduino
  ajusta os pesos pelo CD4051 (Etapa 2). Sem o CD4051 ligado, o treino
  simplesmente nao tem efeito.

  Pinos (iguais ao esquematico):
    D9  PWM passaro  (Timer1, OC1A)      D7  spike (interrupcao INT6)
    D10 PWM cano     (Timer1, OC1B)      D4  erro do treino -> CD4051 COM (3)
    D5  PWM bias     (Timer3, OC3A)      D12 A -> CD4051 (11)
                                         D11 B -> CD4051 (10)
                                         D8  INH -> CD4051 (6), ativo em LOW

  Protocolo serial (linhas de texto, USB):
    navegador -> Arduino
      S <yb> <yg>        alturas 0..1000 (0 = chao), uma vez por quadro
      D <c> <yb> <yg> [canos]  morte: c = 1 embaixo, c = -1 em cima; canos reduz a correcao
      A <0|1>            correcao menor depois de vidas longas (padrao ligado)
      G <pct>            amplitude das entradas em torno do neutro (padrao 100)
      E <0|1>            bias inibe (0, padrao) ou excita (1)
      V <p> <c> <b>      leva cada peso a uma tensao em mV (-1 = nao mexe)
      H <0|1>            refresh: repoe a carga que vaza dos pesos (padrao desligado)
      T <0|1>            desliga / liga o treino
      N <mV>             passo do treino em volts x 1000 (padrao 400)
      Z                  zera os pesos (descarrega os tres capacitores, ~10 s)
      X                  mede a fronteira de decisao (~8 s)
      Q                  sonda os pesos: mede a taxa de spikes com cada sinapse sozinha
      M <i> <s> <ms>     pulso manual na sinapse i (0 passaro, 1 cano, 2 bias), s = 1 carrega, 0 descarrega
    Arduino -> navegador
      F                  houve spike: bater asa
      K                  treino desta morte concluido
      Q <b> <p> <c> <w>  taxas da sonda em Hz: base, passaro, cano, bias
      W <p> <c> <b>      tensao dos pesos em mV, lida direto nos gates (10x por segundo)
      X <yg> <yb>        fronteira: com o cano em yg, o passaro mais alto que ainda bate asa (-1 = nunca)

  Gates ligados nas entradas analogicas (fios permanentes):
    TP7 passaro -> A2    TP7 cano -> A1    TP7 bias -> A0
      L <texto>          mensagem de log
*/

const uint8_t PIN_SPIKE = 7;
const uint8_t PIN_ERR = 4;
const uint8_t PIN_A = 12;
const uint8_t PIN_B = 11;
const uint8_t PIN_INH = 8;

const float DUTY_MAX = 0.62;   // faixa util do PWM (0 a 62 %)
const float DUTY_BIAS = 0.36;  // bias fixo (com amplitude 100 %)
// Amplitude das entradas em torno do neutro (comando G <pct>). Com amplitude
// menor, a tensao dreno-fonte dos 2N7000 fica pequena e eles respondem de forma
// simetrica (excitar e inibir com a mesma forca), em vez de retificar.
float amp = 1.0;
// Sinal do bias (comando E): 1 = excita (puxa o neuronio a bater asa), 0 = inibe.
// Um 2N7000 so empurra para um lado; se o treino zera o peso do bias, o lado esta errado.
bool biasExcita = false;        // a bancada mostrou que o bias certo e o inibitorio
const float BIAS_OFF = 0.08;        // distancia do bias ao neutro, com amplitude 100 %
const float DUTY_ZERO = 310.5 / 1023.0; // entrada zero MEDIDA pela bancada (teste 5); o nominal seria 0,3125
// Regra de treino validada na bancada (testes 12 e 13): o peso anda um passo fixo em VOLTS.
// O Arduino le o gate e calcula o pulso exato. Passaro e cano sobem com o passo cheio e descem
// com metade; a correcao encolhe depois de vidas longas (com piso de 25 %).
float etaV = 0.40;                    // passo em volts (comando N <mV>)
const float KAPPA = 0.5;              // descida de passaro e cano = metade da subida
const float FLOOR_SC = 0.25;          // a correcao nunca encolhe abaixo de 25 %
const float WMAX = 4.6;
const float TAU[3] = { 1.063, 1.109, 1.067 };   // 1 M x 1 uF de cada sinapse, medido no teste 2

volatile uint16_t spikes = 0;
uint16_t spikesSent = 0;
bool trainOn = true;
bool scaleByScore = true;        // vida longa -> correcao menor (comando A)
unsigned long lastFrame = 0;
unsigned long lastW = 0, lastVcc = 0;
float vccMv = 5000;

// Pinos analogicos ligados aos gates (TP7): passaro, cano, bias
const uint8_t PIN_W[3] = { A2, A1, A0 };

float readVccMv() {                 // referencia interna de 1,1 V
  ADMUX = _BV(REFS0) | 0x1E;
  ADCSRB &= ~_BV(MUX5);
  delay(2);
  ADCSRA |= _BV(ADSC);
  while (bit_is_set(ADCSRA, ADSC)) {}
  uint16_t r = ADC;
  return r ? 1100.0 * 1023.0 / r : 5000.0;
}

void sendWeights() {
  Serial.print('W');
  for (uint8_t i = 0; i < 3; i++) {
    analogRead(PIN_W[i]);            // descarta a primeira leitura apos trocar o canal
    uint16_t s = 0;
    for (uint8_t k = 0; k < 4; k++) s += analogRead(PIN_W[i]);
    Serial.print(' ');
    Serial.print((long)(s / 4.0 * vccMv / 1023.0));
  }
  Serial.println();
}

char line[48];
uint8_t lineLen = 0;

void onSpike() { spikes++; }

void setDuty(volatile uint16_t &ocr, float duty) {
  if (duty < 0) duty = 0;
  if (duty > 1) duty = 1;
  ocr = (uint16_t)(duty * 1023.0 + 0.5);
}

void setInputs(float yb, float yg) {
  setDuty(OCR1A, DUTY_ZERO + amp * DUTY_MAX * (yb - 0.5));   // passaro direto
  setDuty(OCR1B, DUTY_ZERO - amp * DUTY_MAX * (yg - 0.5));   // cano invertido
}

void applyBias() {
  setDuty(OCR3A, DUTY_ZERO + (biasExcita ? -1 : 1) * amp * BIAS_OFF);
}

void setupPwm() {
  pinMode(9, OUTPUT);
  pinMode(10, OUTPUT);
  pinMode(5, OUTPUT);
  // Timer1: Fast PWM 10 bits, sem prescaler -> 16 MHz / 1024 = 15,6 kHz
  TCCR1A = _BV(COM1A1) | _BV(COM1B1) | _BV(WGM11) | _BV(WGM10);
  TCCR1B = _BV(WGM12) | _BV(CS10);
  // Timer3: mesmo modo, saida OC3A no D5
  TCCR3A = _BV(COM3A1) | _BV(WGM31) | _BV(WGM30);
  TCCR3B = _BV(WGM32) | _BV(CS30);
  setDuty(OCR1A, DUTY_ZERO);
  setDuty(OCR1B, DUTY_ZERO);
  applyBias();
}

void selectSynapse(uint8_t n) {
  digitalWrite(PIN_A, n & 1);
  digitalWrite(PIN_B, (n >> 1) & 1);
}

// Um pulso de treino: carrega (up=true, ERR em 5 V) ou descarrega (ERR em 0 V)
void pulse(uint8_t n, bool up, float ms) {
  if (ms < 0.2) return;
  digitalWrite(PIN_INH, HIGH);
  selectSynapse(n);
  digitalWrite(PIN_ERR, up ? HIGH : LOW);
  delayMicroseconds(20);
  digitalWrite(PIN_INH, LOW);
  unsigned long us = (unsigned long)(ms * 1000.0);
  if (us > 16000) delay(us / 1000); else delayMicroseconds(us);
  digitalWrite(PIN_INH, HIGH);
}

// ---------- definir e manter pesos (comandos V e H) ----------
// Com os gates ligados em A2/A1/A0 da para levar cada peso a uma tensao escolhida
// e, se pedido, repor a carga que vaza (refresh, como numa memoria DRAM).
long target[3] = { -1, -1, -1 };    // alvo em mV; -1 = peso livre
bool keepOn = false;
unsigned long lastKeep = 0;
uint8_t keepIdx = 0;

float readGateMv(uint8_t i) {
  analogRead(PIN_W[i]);
  uint16_t s = 0;
  for (uint8_t k = 0; k < 16; k++) s += analogRead(PIN_W[i]);
  return s / 16.0 * vccMv / 1023.0;
}

// Um pulso em direcao ao alvo; devolve true se ja esta dentro da tolerancia
bool nudge(uint8_t i, float alvo, float tol, float maxMs) {
  float v = readGateMv(i);
  float err = alvo - v;
  if (fabs(err) <= tol) return true;
  float rail = err > 0 ? vccMv : 0;
  float frac = err / (rail - v);           // fracao do caminho ate o trilho
  if (frac > 0.95) frac = 0.95;
  float ms = -1000.0 * log(1.0 - frac);    // tau = 1 M x 1 uF = 1 s
  if (ms > maxMs) ms = maxMs;
  if (ms < 0.3) ms = 0.3;
  pulse(i, err > 0, ms);
  return false;
}

void setWeights(long a, long b, long c) {
  const long t[3] = { a, b, c };
  const char *nome[3] = { "passaro", "cano", "bias" };
  for (uint8_t i = 0; i < 3; i++) {
    if (t[i] < 0) continue;
    target[i] = t[i];
    for (uint8_t k = 0; k < 30; k++) {
      if (nudge(i, t[i], 5, 2500)) break;
      delay(5);
    }
    Serial.print(F("L peso "));
    Serial.print(nome[i]);
    Serial.print(F(" = "));
    Serial.print(readGateMv(i) / 1000.0, 3);
    Serial.println(F(" V"));
  }
}

void captureTargets() {
  for (uint8_t i = 0; i < 3; i++) target[i] = (long)readGateMv(i);
}

// Regra do perceptron aplicada na morte (a mesma da simulacao em Python):
// direcao = sinal(erro * x_i), duracao proporcional a |x_i|
void train(int cause, float yb, float yg, float scale) {
  float x[3] = { 0.5f - yb, yg - 0.5f, biasExcita ? 0.5f : -0.5f };
  float sc = scale < FLOOR_SC ? FLOOR_SC : scale;
  float vcc = vccMv / 1000.0;
  const char *nome[3] = { "passaro", "cano", "bias" };
  for (uint8_t i = 0; i < 3; i++) {
    float g = readGateMv(i) / 1000.0;
    float d = etaV * cause * x[i];
    if (i == 2) d *= sc;
    else if (d < 0) d *= KAPPA * sc;
    float alvo = g + d;
    if (alvo < 0) alvo = 0;
    if (alvo > WMAX) alvo = WMAX;
    float dv = alvo - g;
    if (fabs(dv) < 0.002 || (dv < 0 && g < 0.01)) continue;
    // tempo para o RC andar dv: carga rumo a VCC, descarga rumo a 0 V
    float frac = dv > 0 ? 1.0 - dv / (vcc - g) : 1.0 + dv / g;
    if (frac < 0.02) frac = 0.02;
    float ms = -TAU[i] * log(frac) * 1000.0;
    if (ms > 2000) ms = 2000;
    pulse(i, dv > 0, ms);
    Serial.print(F("L "));
    Serial.print(nome[i]);
    Serial.print(dv > 0 ? F(" +") : F(" "));
    Serial.print(dv * 1000, 0);
    Serial.print(F(" mV ("));
    Serial.print(ms, 1);
    Serial.println(F(" ms)"));
  }
  if (keepOn) captureTargets();
}

void zeroWeights() {
  Serial.println(F("L zerando pesos (~10 s)"));
  for (uint8_t i = 0; i < 3; i++) {
    selectSynapse(i);
    digitalWrite(PIN_ERR, LOW);
    delayMicroseconds(20);
    digitalWrite(PIN_INH, LOW);
    delay(1700);                   // ~1,7 tau por canal...
    digitalWrite(PIN_INH, HIGH);
  }
  // ...e uma segunda passada para chegar perto de zero
  for (uint8_t i = 0; i < 3; i++) {
    selectSynapse(i);
    digitalWrite(PIN_INH, LOW);
    delay(1700);
    digitalWrite(PIN_INH, HIGH);
  }
  Serial.println(F("L pesos zerados"));
  if (keepOn) captureTargets();
  Serial.println(F("K"));
}

// Conta spikes durante ms milissegundos sem gerar flaps no jogo
uint16_t countSpikes(uint16_t ms) {
  noInterrupts(); uint16_t a = spikes; interrupts();
  delay(ms);
  noInterrupts(); uint16_t b = spikes; interrupts();
  spikesSent = b;
  return b - a;
}

// Sonda dos pesos: todas as entradas em zero (duty 31 %) e uma sinapse por vez
// na excitacao maxima (duty 0). A taxa de spikes cresce com a condutancia do
// 2N7000, ou seja, com o peso guardado no capacitor. Nao toca nos gates.
void probe() {
  uint16_t o1 = OCR1A, o2 = OCR1B, o3 = OCR3A;
  uint16_t r[4];
  for (uint8_t k = 0; k < 4; k++) {
    setDuty(OCR1A, DUTY_ZERO);
    setDuty(OCR1B, DUTY_ZERO);
    setDuty(OCR3A, DUTY_ZERO);
    if (k == 1) OCR1A = 0;
    if (k == 2) OCR1B = 0;
    if (k == 3) OCR3A = 0;
    delay(30);
    r[k] = countSpikes(250) * 4;
  }
  OCR1A = o1; OCR1B = o2; OCR3A = o3;
  Serial.print(F("Q"));
  for (uint8_t k = 0; k < 4; k++) { Serial.print(' '); Serial.print(r[k]); }
  Serial.println();
}

// Fronteira de decisao: com o cano parado em 0,3 / 0,5 / 0,7, varre a altura
// do passaro e acha a mais alta em que o neuronio ainda dispara (bate asa).
void boundary() {
  const float ygs[3] = { 0.3, 0.5, 0.7 };
  for (uint8_t j = 0; j < 3; j++) {
    int last = -1;
    for (int k = 0; k <= 50; k++) {
      float yb = k / 50.0;
      setInputs(yb, ygs[j]);
      delay(25);
      noInterrupts(); uint16_t a = spikes; interrupts();
      delay(25);
      noInterrupts(); uint16_t b = spikes; interrupts();
      if (b != a) last = k * 20;
    }
    Serial.print(F("X "));
    Serial.print((int)(ygs[j] * 1000));
    Serial.print(' ');
    Serial.println(last);
  }
  setInputs(0.5, 0.5);
  noInterrupts(); spikesSent = spikes; interrupts();
  lastFrame = millis();
  Serial.println(F("K"));
}

void handleLine(char *s) {
  char cmd = s[0];
  if (cmd == 'S') {
    int yb, yg;
    if (sscanf(s + 1, "%d %d", &yb, &yg) == 2) {
      setInputs(yb / 1000.0, yg / 1000.0);
      lastFrame = millis();
    }
  } else if (cmd == 'D') {
    int c, yb, yg, score = 0;
    int nArgs = sscanf(s + 1, "%d %d %d %d", &c, &yb, &yg, &score);
    if (nArgs >= 3) {
      // Quem jogou bem errou pouco: a correcao cai com o numero de canos da vida
      float scale = (scaleByScore && score > 0) ? 1.0f / (1.0f + score) : 1.0f;
      if (trainOn) train(c > 0 ? 1 : -1, yb / 1000.0, yg / 1000.0, scale);
      sendWeights();
      Serial.println(F("K"));
    }
  } else if (cmd == 'V') {
    long a, b, c;
    if (sscanf(s + 1, "%ld %ld %ld", &a, &b, &c) == 3) setWeights(a, b, c);
    noInterrupts(); spikesSent = spikes; interrupts();
    lastFrame = millis();
    Serial.println(F("K"));
  } else if (cmd == 'H') {
    keepOn = atoi(s + 1) != 0;
    if (keepOn) captureTargets();
    Serial.println(keepOn ? F("L refresh dos pesos: ligado") : F("L refresh dos pesos: desligado"));
  } else if (cmd == 'E') {
    biasExcita = atoi(s + 1) != 0;
    applyBias();
    Serial.println(biasExcita ? F("L bias excitatorio") : F("L bias inibitorio"));
  } else if (cmd == 'G') {
    int v = atoi(s + 1);
    if (v >= 5 && v <= 100) amp = v / 100.0;
    applyBias();
    Serial.print(F("L amplitude das entradas = "));
    Serial.print((int)(amp * 100));
    Serial.println(F(" %"));
  } else if (cmd == 'A') {
    scaleByScore = atoi(s + 1) != 0;
    Serial.println(scaleByScore ? F("L correcao proporcional a vida: ligada") : F("L correcao proporcional a vida: desligada"));
  } else if (cmd == 'T') {
    trainOn = atoi(s + 1) != 0;
    Serial.println(trainOn ? F("L treino ligado") : F("L treino desligado"));
  } else if (cmd == 'N') {
    int v = atoi(s + 1);
    if (v >= 10 && v <= 2000) etaV = v / 1000.0;
    Serial.print(F("L passo do treino = "));
    Serial.print((int)(etaV * 1000));
    Serial.println(F(" mV"));
  } else if (cmd == 'Z') {
    zeroWeights();
  } else if (cmd == 'X') {
    boundary();
  } else if (cmd == 'Q') {
    probe();
  } else if (cmd == 'M') {
    int i, up, ms;
    if (sscanf(s + 1, "%d %d %d", &i, &up, &ms) == 3 && i >= 0 && i < 3) {
      pulse(i, up != 0, ms);
      if (keepOn) captureTargets();
      Serial.print(F("L pulso manual sinapse "));
      Serial.print(i);
      Serial.print(up ? F(" +") : F(" -"));
      Serial.print(ms);
      Serial.println(F(" ms"));
    }
  }
}

void setup() {
  pinMode(PIN_INH, OUTPUT);
  digitalWrite(PIN_INH, HIGH);     // pesos isolados desde o primeiro instante
  pinMode(PIN_ERR, OUTPUT);
  pinMode(PIN_A, OUTPUT);
  pinMode(PIN_B, OUTPUT);
  pinMode(PIN_SPIKE, INPUT);
  setupPwm();
  attachInterrupt(digitalPinToInterrupt(PIN_SPIKE), onSpike, RISING);
  // A0, A1, A2 so analogicos: desliga o buffer digital (menos fuga nos gates)
  DIDR0 |= _BV(ADC7D) | _BV(ADC6D) | _BV(ADC5D);
  Serial.begin(115200);
  vccMv = readVccMv();
}

void loop() {
  // spikes -> bater asa
  noInterrupts();
  uint16_t n = spikes;
  interrupts();
  if (n != spikesSent) {
    spikesSent = n;
    Serial.println('F');
  }

  // le comandos sem bloquear
  while (Serial.available()) {
    char c = Serial.read();
    if (c == '\n' || c == '\r') {
      if (lineLen) {
        line[lineLen] = 0;
        handleLine(line);
        lineLen = 0;
      }
    } else if (lineLen < sizeof(line) - 1) {
      line[lineLen++] = c;
    }
  }

  // refresh: um peso por vez, a cada 400 ms, repoe o que vazou (pulso curto)
  if (keepOn && millis() - lastKeep > 400) {
    lastKeep = millis();
    if (target[keepIdx] >= 0) nudge(keepIdx, target[keepIdx], 6, 5);
    keepIdx = (keepIdx + 1) % 3;
  }

  // pesos medidos direto nos gates, 10 vezes por segundo
  if (millis() - lastVcc > 2000) { lastVcc = millis(); vccMv = readVccMv(); }
  // a bancada mostrou que ler sem parar triplica a fuga: 1 leitura por segundo
  if (millis() - lastW > 1000) { lastW = millis(); sendWeights(); }

  // sem quadros do navegador: entradas neutras, neuronio quieto
  if (millis() - lastFrame > 500) {
    setDuty(OCR1A, DUTY_ZERO);
    setDuty(OCR1B, DUTY_ZERO);
  }
}
