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
      D <c> <yb> <yg>    morte: c = 1 morreu embaixo, c = -1 morreu em cima
      T <0|1>            desliga / liga o treino
      P <ms>             duracao do pulso de carga (padrao 33 ms)
      Z                  zera os pesos (descarrega os tres capacitores, ~10 s)
      Q                  sonda os pesos: mede a taxa de spikes com cada sinapse sozinha
      M <i> <s> <ms>     pulso manual na sinapse i (0 passaro, 1 cano, 2 bias), s = 1 carrega, 0 descarrega
    Arduino -> navegador
      F                  houve spike: bater asa
      K                  treino desta morte concluido
      Q <b> <p> <c> <w>  taxas da sonda em Hz: base, passaro, cano, bias
      L <texto>          mensagem de log
*/

const uint8_t PIN_SPIKE = 7;
const uint8_t PIN_ERR = 4;
const uint8_t PIN_A = 12;
const uint8_t PIN_B = 11;
const uint8_t PIN_INH = 8;

const float DUTY_MAX = 0.62;   // faixa util do PWM (0 a 62 %)
const float DUTY_BIAS = 0.36;  // bias fixo
const float DUTY_ZERO = 0.31;  // equivale a entrada zero (V = VREF)
const float DOWN_SCALE = 0.25; // pulso de descarga = 25 % do de carga

volatile uint16_t spikes = 0;
uint16_t spikesSent = 0;
bool trainOn = true;
uint16_t pulseMs = 33;
unsigned long lastFrame = 0;

char line[48];
uint8_t lineLen = 0;

void onSpike() { spikes++; }

void setDuty(volatile uint16_t &ocr, float duty) {
  if (duty < 0) duty = 0;
  if (duty > 1) duty = 1;
  ocr = (uint16_t)(duty * 1023.0 + 0.5);
}

void setInputs(float yb, float yg) {
  setDuty(OCR1A, DUTY_MAX * yb);          // passaro direto
  setDuty(OCR1B, DUTY_MAX * (1.0 - yg));  // cano invertido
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
  setDuty(OCR3A, DUTY_BIAS);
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

// Regra do perceptron aplicada na morte (a mesma da simulacao em Python):
// direcao = sinal(erro * x_i), duracao proporcional a |x_i|
void train(int cause, float yb, float yg) {
  float x[3] = { 0.5f - yb, yg - 0.5f, -0.5f };
  const char *nome[3] = { "passaro", "cano", "bias" };
  for (uint8_t i = 0; i < 3; i++) {
    float s = cause * x[i];
    if (s == 0) continue;
    bool up = s > 0;
    float gate = fabs(x[i]) * 2.0f;
    if (gate > 1) gate = 1;
    float ms = pulseMs * gate * (up ? 1.0f : DOWN_SCALE);
    pulse(i, up, ms);
    Serial.print(F("L "));
    Serial.print(nome[i]);
    Serial.print(up ? F(" +") : F(" -"));
    Serial.print(ms, 1);
    Serial.println(F(" ms"));
  }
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

void handleLine(char *s) {
  char cmd = s[0];
  if (cmd == 'S') {
    int yb, yg;
    if (sscanf(s + 1, "%d %d", &yb, &yg) == 2) {
      setInputs(yb / 1000.0, yg / 1000.0);
      lastFrame = millis();
    }
  } else if (cmd == 'D') {
    int c, yb, yg;
    if (sscanf(s + 1, "%d %d %d", &c, &yb, &yg) == 3) {
      if (trainOn) train(c > 0 ? 1 : -1, yb / 1000.0, yg / 1000.0);
      Serial.println(F("K"));
    }
  } else if (cmd == 'T') {
    trainOn = atoi(s + 1) != 0;
    Serial.println(trainOn ? F("L treino ligado") : F("L treino desligado"));
  } else if (cmd == 'P') {
    int v = atoi(s + 1);
    if (v >= 1 && v <= 500) pulseMs = v;
    Serial.print(F("L pulso = "));
    Serial.print(pulseMs);
    Serial.println(F(" ms"));
  } else if (cmd == 'Z') {
    zeroWeights();
  } else if (cmd == 'Q') {
    probe();
  } else if (cmd == 'M') {
    int i, up, ms;
    if (sscanf(s + 1, "%d %d %d", &i, &up, &ms) == 3 && i >= 0 && i < 3) {
      pulse(i, up != 0, ms);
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
  Serial.begin(115200);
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

  // sem quadros do navegador: entradas neutras, neuronio quieto
  if (millis() - lastFrame > 500) {
    setDuty(OCR1A, DUTY_ZERO);
    setDuty(OCR1B, DUTY_ZERO);
  }
}
