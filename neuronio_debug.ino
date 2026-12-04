/*
  Depuracao do neuronio analogico - Arduino Leonardo
  --------------------------------------------------
  Usa o A0 como ponta de prova: um jumper do A0 ate o ponto do circuito que
  cada teste pede. Abra o Monitor Serial (115200, "Nova linha"), digite o
  comando, leia o resultado, mude o jumper de lugar e rode o proximo.

  Comandos (digite "ajuda" para ver de novo):
  Os pontos TP1 a TP7 sao os marcadores laranja do esquematico em HTML.
    mapa              lista os pontos TP e onde encostar o jumper
    rapido            sem jumper: o neuronio dispara? (conta spikes no D7)
    vref              TP1: pino 1 do LM324
    soma              TP2: pino 6 do LM324
    membrana          TP3: pino 7 do LM324
    spike             TP4: pino 8 do LM324
    pwm p|c|b         TP5: ponta do resistor de 10k ligada ao Arduino (D9, D10 ou D5)
    filtro p|c|b      TP6: no entre RI (10k), RR (1k), CF (1 uF) e o dreno do 2N7000
    peso p|c|b        TP7: gate do 2N7000 (encontro de CW e RW)
    treino p|c|b      TP7: aplica pulsos pelo CD4051 e mede a resposta
    carregar p|c|b <ms>   um pulso de carga longo (ex.: carregar p 1500)
    zerar p|c|b       descarrega o peso (5 s)
  p = passaro, c = cano, b = bias
*/

#include <avr/io.h>

const uint8_t PIN_SPIKE = 7, PIN_ERR = 4, PIN_A = 12, PIN_B = 11, PIN_INH = 8;
const float DUTY_ZERO = 0.3125;   // VREF / VCC = 1 k / 3,2 k: entrada zero
const float DUTY_BIAS = 0.36;
const float DUTY_MAX = 0.62;

volatile uint16_t spikes = 0;
float vcc = 5.0;
volatile uint16_t *const OCR[3] = { &OCR1A, &OCR1B, &OCR3A };
const char *const NOME[3] = { "passaro", "cano", "bias" };

// definida antes de qualquer funcao: a IDE do Arduino gera os prototipos no topo
struct Varredura { float vmin, vmax, vmed; uint16_t pulsos, amostras; };

void onSpike() { spikes++; }

// ---------- saidas ----------
void setDuty(uint8_t i, float d) {
  if (d < 0) d = 0;
  if (d > 1) d = 1;
  *OCR[i] = (uint16_t)(d * 1023.0 + 0.5);
}
void neutro() { setDuty(0, DUTY_ZERO); setDuty(1, DUTY_ZERO); setDuty(2, DUTY_ZERO); }
void modoJogo() { setDuty(0, DUTY_ZERO); setDuty(1, DUTY_ZERO); setDuty(2, DUTY_BIAS); }

void selectSynapse(uint8_t n) { digitalWrite(PIN_A, n & 1); digitalWrite(PIN_B, (n >> 1) & 1); }
void pulso(uint8_t n, bool up, unsigned long ms) {
  digitalWrite(PIN_INH, HIGH);
  selectSynapse(n);
  digitalWrite(PIN_ERR, up ? HIGH : LOW);
  delayMicroseconds(20);
  digitalWrite(PIN_INH, LOW);
  delay(ms);
  digitalWrite(PIN_INH, HIGH);
}

// ---------- medidas ----------
float lerVcc() {                       // referencia interna de 1,1 V (+-10 %)
  ADMUX = _BV(REFS0) | 0x1E;
  ADCSRB &= ~_BV(MUX5);
  delay(3);
  ADCSRA |= _BV(ADSC);
  while (bit_is_set(ADCSRA, ADSC)) {}
  uint16_t r = ADC;
  analogRead(A0);                      // devolve o ADC ao A0
  return r ? 1.1 * 1023.0 / r : 5.0;
}

float razaoA0(uint16_t n) {       // fracao de VCC no A0
  uint32_t s = 0;
  analogRead(A0);
  for (uint16_t i = 0; i < n; i++) s += analogRead(A0);
  return s / (n * 1023.0);
}
float voltsA0(uint16_t n) { return razaoA0(n) * vcc; }

// Amostragem rapida (~60 kHz) por ms milissegundos; conta pulsos acima de limiar (V)
Varredura varrer(uint16_t ms, float limiar) {
  Varredura v = { 99, -1, 0, 0, 0 };
  uint8_t old = ADCSRA;
  ADCSRA = (ADCSRA & ~7) | 4;          // prescaler 16
  analogRead(A0);
  bool acima = false;
  float soma = 0;
  unsigned long t0 = millis();
  while (millis() - t0 < ms) {
    float x = analogRead(A0) * vcc / 1023.0;
    if (x < v.vmin) v.vmin = x;
    if (x > v.vmax) v.vmax = x;
    soma += x;
    v.amostras++;
    if (!acima && x > limiar) { acima = true; v.pulsos++; }
    else if (acima && x < limiar - 0.2) acima = false;
  }
  ADCSRA = old;
  v.vmed = soma / v.amostras;
  return v;
}

uint16_t contarSpikes(uint16_t ms) {
  noInterrupts(); uint16_t a = spikes; interrupts();
  delay(ms);
  noInterrupts(); uint16_t b = spikes; interrupts();
  return b - a;
}

// ---------- impressao ----------
void v(const __FlashStringHelper *rot, float x) { Serial.print(rot); Serial.print(x, 3); Serial.println(F(" V")); }
void ok(const __FlashStringHelper *s) { Serial.print(F("  [OK] ")); Serial.println(s); }
void falha(const __FlashStringHelper *s) { Serial.print(F("  [FALHA] ")); Serial.println(s); }
void atencao(const __FlashStringHelper *s) { Serial.print(F("  [ATENCAO] ")); Serial.println(s); }
void dica(const __FlashStringHelper *s) { Serial.print(F("     -> ")); Serial.println(s); }
void proximo(const __FlashStringHelper *s) { Serial.print(F("\nPROXIMO: ")); Serial.println(s); Serial.println(); }
void titulo(const __FlashStringHelper *s) { Serial.println(); Serial.print(F("=== ")); Serial.print(s); Serial.println(F(" ===")); }
float vrefEsperado() { return DUTY_ZERO * vcc; }

int sinapse(const char *s) {
  while (*s == ' ') s++;
  if (*s == 'p') return 0;
  if (*s == 'c') return 1;
  if (*s == 'b') return 2;
  return -1;
}

// Mostra em qual coluna do esquematico encostar o jumper
const char *const SUF[3] = { "P", "C", "B" };
const char *const PINO[3] = { "D9", "D10", "D5" };
void coluna(int n, uint8_t tp) {
  Serial.print(F("  coluna: ")); Serial.print(NOME[n]);
  Serial.print(F(" (RI")); Serial.print(SUF[n]); Serial.print(F(", M")); Serial.print(SUF[n]);
  Serial.print(F(", CW")); Serial.print(SUF[n]); Serial.print(F(", PWM no ")); Serial.print(PINO[n]);
  Serial.print(F(")  ->  jumper no TP")); Serial.println(tp);
}

void mapa() {
  titulo(F("PONTOS DE MEDICAO (marcadores laranja do esquematico)"));
  Serial.println(F("  ponto  onde encostar o jumper do A0                         comando"));
  Serial.println(F("  -      nenhum lugar                                         rapido"));
  Serial.println(F("  TP1    pino 1 do LM324 (VREF)                               vref"));
  Serial.println(F("  TP2    pino 6 do LM324 (SOMA)                               soma"));
  Serial.println(F("  TP3    pino 7 do LM324 (MEMBRANA)                           membrana"));
  Serial.println(F("  TP4    pino 8 do LM324 (SPIKE)                              spike"));
  Serial.println(F("  TP5    ponta do RI 10k ligada ao D9 / D10 / D5              pwm p|c|b"));
  Serial.println(F("  TP6    encontro de RI 10k, RR 1k, + do CF e dreno           filtro p|c|b"));
  Serial.println(F("  TP7    gate do 2N7000 (encontro de RW 1M e CW 1uF)          peso p|c|b, treino p|c|b"));
  Serial.println(F("  TP5 a TP7 existem nas 3 colunas: p = passaro, c = cano, b = bias"));
  Serial.println(F("  LM324: chanfro a esquerda, pinos 1-7 embaixo (esq->dir), 8-14 em cima (dir->esq)"));
  Serial.println(F("  2N7000: face plana para voce, S G D da esquerda para a direita"));
}

// ---------- testes ----------
void testeRapido() {
  titulo(F("PASSO 0 · RAPIDO: o neuronio dispara? (sem jumper)"));
  modoJogo(); setDuty(0, DUTY_MAX); setDuty(2, DUTY_BIAS); delay(50);
  uint16_t inib = contarSpikes(300);
  neutro(); delay(50);
  uint16_t base = contarSpikes(300);
  uint16_t r[3];
  for (uint8_t i = 0; i < 3; i++) {
    neutro(); setDuty(i, 0); delay(50);
    r[i] = contarSpikes(300);
  }
  modoJogo();
  Serial.print(F("  spikes em 300 ms | inibido: ")); Serial.print(inib);
  Serial.print(F(" | tudo neutro: ")); Serial.print(base);
  Serial.print(F(" | so passaro: ")); Serial.print(r[0]);
  Serial.print(F(" | so cano: ")); Serial.print(r[1]);
  Serial.print(F(" | so bias: ")); Serial.println(r[2]);
  bool algum = r[0] || r[1] || r[2];
  if (inib) atencao(F("dispara mesmo inibido: membrana nao desce ou o comparador oscila sozinho."));
  else ok(F("inibido fica quieto."));
  if (base) atencao(F("dispara com entradas zeradas: offset ou bias. Normal se for poucos spikes."));
  if (algum) ok(F("o neuronio dispara e o D7 recebe os spikes."));
  else {
    falha(F("nenhuma sinapse fez o neuronio disparar."));
    dica(F("se os pesos estao zerados isso e esperado: rode 'carregar p 1500' e repita 'rapido'."));
    dica(F("se continuar 0, siga os pontos TP1 a TP7, a partir de 'vref'."));
  }
  proximo(F("jumper do A0 no TP1 (pino 1 do LM324) e envie: vref"));
}

void testeVref() {
  titulo(F("TP1 · VREF (pino 1 do LM324)"));
  float x = voltsA0(64), e = vrefEsperado();
  v(F("  medido:   "), x); v(F("  esperado: "), e);
  if (fabs(x - e) < 0.08) ok(F("VREF certo."));
  else if (x < 0.1) { falha(F("VREF em zero.")); dica(F("LM324 sem alimentacao (pino 4 no 5V, 11 no GND) ou RT/RB soltos.")); }
  else if (x > vcc - 0.3) { falha(F("VREF no 5V.")); dica(F("RB (1k) aberto ou o seguidor U1A ligado errado (pino 2 deve ir ao pino 1).")); }
  else { falha(F("VREF fora do esperado.")); dica(F("confira os valores: RT = 2,2k do 5V ao pino 3, RB = 1k do pino 3 ao GND.")); }
  proximo(F("jumper no TP2 (pino 6 do LM324) e envie: soma"));
}

void testeSoma() {
  titulo(F("TP2 · SOMA (pino 6, entrada inversora do integrador)"));
  modoJogo(); delay(50);
  Varredura s = varrer(300, 9);
  float e = vrefEsperado();
  v(F("  minimo:   "), s.vmin); v(F("  maximo:   "), s.vmax); v(F("  esperado: ~"), e);
  if (fabs(s.vmed - e) < 0.05) ok(F("a soma esta presa em VREF, como deve (terra virtual)."));
  else if (s.vmed < e - 0.05) { atencao(F("soma abaixo de VREF: o integrador saturou embaixo.")); dica(F("normal se a membrana estiver em ~1 V (grampo do DCL). Veja 'membrana'.")); }
  else { falha(F("soma acima de VREF: integrador saturado em cima ou pino 6 desconectado.")); dica(F("confira CM (100 nF) e RLK (7 x 1M) entre os pinos 6 e 7.")); }
  proximo(F("jumper no TP3 (pino 7 do LM324) e envie: membrana"));
}

void testeMembrana() {
  titulo(F("TP3 · MEMBRANA (pino 7)"));
  float e = vrefEsperado();
  modoJogo(); setDuty(0, DUTY_MAX); delay(80);
  noInterrupts(); uint16_t a = spikes; interrupts();
  Varredura i = varrer(300, e);
  noInterrupts(); uint16_t si = spikes - a; interrupts();
  neutro(); setDuty(0, 0); delay(80);
  noInterrupts(); a = spikes; interrupts();
  Varredura x = varrer(300, e);
  noInterrupts(); uint16_t sx = spikes - a; interrupts();
  modoJogo();
  Serial.print(F("  inibido : min ")); Serial.print(i.vmin, 3); Serial.print(F(" V  max ")); Serial.print(i.vmax, 3);
  Serial.print(F(" V  spikes D7 ")); Serial.println(si);
  Serial.print(F("  excitado: min ")); Serial.print(x.vmin, 3); Serial.print(F(" V  max ")); Serial.print(x.vmax, 3);
  Serial.print(F(" V  cruzou VREF ")); Serial.print(x.pulsos); Serial.print(F("x  spikes D7 ")); Serial.println(sx);
  Serial.print(F("  referencia: VREF = ")); Serial.print(e, 3); Serial.print(F(" V, grampo ~ ")); Serial.print(e - 0.6, 2); Serial.println(F(" V"));

  if (i.vmax < 0.2 && x.vmax < 0.2) { falha(F("membrana em 0 V o tempo todo.")); dica(F("pino 5 nao esta em VREF, ou a saida do U1B esta em curto.")); }
  else if (x.vmin > vcc - 1.8) { falha(F("membrana presa no alto.")); dica(F("o reset nao descarrega: confira DRS (faixa para o RRS) e RRS 2,2k ate o pino 6.")); }
  else if (x.vmax - x.vmin > 0.1 && x.vmax > e) ok(F("excitada, a membrana sobe ate o limiar e e resetada: o integrador funciona."));
  else if (x.vmax < e) {
    falha(F("excitada, a membrana nao chega em VREF."));
    dica(F("a corrente da sinapse do passaro nao chega: rode 'peso p' (o peso pode estar zerado) e 'filtro p'."));
  } else atencao(F("membrana parada perto de VREF: sem corrente de entrada ou comparador nao reseta."));
  if (i.vmax > e + 0.05) atencao(F("inibida ainda passa de VREF: a inibicao nao chega (bias ou passaro)."));
  proximo(F("jumper no TP4 (pino 8 do LM324) e envie: spike"));
}

void testeSpike() {
  titulo(F("TP4 · SPIKE (pino 8, saida do comparador)"));
  neutro(); setDuty(0, 0); delay(80);
  noInterrupts(); uint16_t a = spikes; interrupts();
  Varredura s = varrer(300, 2.0);
  noInterrupts(); uint16_t sd = spikes - a; interrupts();
  modoJogo();
  v(F("  nivel baixo: "), s.vmin); v(F("  nivel alto:  "), s.vmax);
  Serial.print(F("  pulsos vistos no A0: ")); Serial.print(s.pulsos);
  Serial.print(F("   spikes contados no D7: ")); Serial.println(sd);
  if (s.pulsos == 0 && s.vmax < 2.0) {
    falha(F("o comparador nao dispara."));
    dica(F("se 'membrana' mostrou a membrana passando de VREF: confira pino 10 (RH1 1k da membrana), pino 9 em VREF."));
    dica(F("se a membrana nao passou de VREF, o problema esta antes (sinapses ou pesos)."));
  } else if (s.pulsos == 0 && s.vmin > 2.0) {
    falha(F("comparador travado no alto.")); dica(F("pino 9 deve estar em VREF; confira CPF/RPF e se RH1 nao vai ao pino 9 por engano."));
  } else if (sd == 0) {
    falha(F("ha spikes no pino 8, mas o D7 nao recebe."));
    if (s.vmax < 3.1) dica(F("o nivel alto esta abaixo de ~3 V, limite do Leonardo. Teste trocar RSP por um fio."));
    dica(F("confira o RSP (1k) do pino 8 ate o D7."));
  } else ok(F("spikes no pino 8 chegam ao D7."));
  proximo(F("jumper no TP5 da coluna do passaro (ponta do RIP ligada ao D9) e envie: pwm p"));
}

void testePwm(int n) {
  titulo(F("TP5 · PWM no resistor de entrada"));
  coluna(n, 5);
  const float d[3] = { 0, DUTY_ZERO, DUTY_MAX };
  bool bom = true;
  for (uint8_t k = 0; k < 3; k++) {
    neutro(); setDuty(n, d[k]); delay(20);
    float m = razaoA0(400);           // media de muitas amostras = duty
    Serial.print(F("  duty ")); Serial.print(d[k] * 100, 0); Serial.print(F("%  -> medido ")); Serial.print(m * 100, 1); Serial.println(F("%"));
    if (fabs(m - d[k]) > 0.06) bom = false;
  }
  modoJogo();
  if (bom) ok(F("o PWM chega ao resistor de entrada."));
  else { falha(F("o PWM medido nao bate.")); dica(F("jumper no pino errado ou fio do D9/D10/D5 fora do lugar.")); }
  proximo(F("jumper no TP6 da mesma coluna (RI, RR, + do CF e dreno) e envie: filtro p (ou c, b)"));
}

void testeFiltro(int n) {
  titulo(F("TP6 · NO DA SINAPSE (dreno do 2N7000)"));
  coluna(n, 6);
  const float d[3] = { 0, DUTY_ZERO, DUTY_MAX };
  float r[3];
  for (uint8_t k = 0; k < 3; k++) {
    neutro(); setDuty(n, d[k]); delay(40);
    r[k] = razaoA0(128);
    float desl = DUTY_ZERO + (d[k] - DUTY_ZERO) / 11.0;
    Serial.print(F("  duty ")); Serial.print(d[k] * 100, 0); Serial.print(F("%: ")); Serial.print(r[k] * vcc, 3);
    Serial.print(F(" V   (MOSFET desligado daria ")); Serial.print(desl * vcc, 3); Serial.println(F(" V)"));
  }
  modoJogo();
  float abert = (r[2] - r[0]) * vcc, esperada = (DUTY_MAX / 11.0) * vcc;
  Serial.print(F("  variacao 0% -> 62%: ")); Serial.print(abert, 3); Serial.print(F(" V  (desligado: ")); Serial.print(esperada, 3); Serial.println(F(" V)"));
  if (fabs(r[1] - DUTY_ZERO) > 0.012) { falha(F("com duty neutro o no nao fica em VREF.")); dica(F("RR (1k) nao esta ligado em VREF, ou CF invertido/vazando.")); }
  if (abert > esperada * 1.5) { falha(F("variacao grande demais.")); dica(F("RR (1k) aberto: o no segue o PWM direto. Confira o 1k ate VREF.")); }
  else if (abert < 0.03) ok(F("o no fica preso em VREF: o 2N7000 conduz forte (peso alto). Normal com o gate em 5V."));
  else if (abert > esperada * 0.8) ok(F("o no segue o divisor: o 2N7000 esta desligado (peso baixo). Filtro e divisor certos."));
  else ok(F("2N7000 conduzindo parcialmente: o peso esta na janela util."));
  proximo(F("jumper no TP7 da mesma coluna (gate do 2N7000) e envie: peso p (ou c, b)"));
}

void testePeso(int n) {
  titulo(F("TP7 · PESO (gate do 2N7000)"));
  coluna(n, 7);
  float x = voltsA0(32), lim = vrefEsperado() + 1.8;
  v(F("  gate: "), x);
  Serial.print(F("  o 2N7000 so comeca a conduzir acima de ~")); Serial.print(lim, 2);
  Serial.println(F(" V (VREF + limiar ~1,8 V; varia de peca para peca)"));
  if (x > vcc - 0.15) ok(F("gate no 5V: peso no maximo (ligacao fixa da Etapa 1?)."));
  else if (x > lim) ok(F("peso acima do limiar: essa sinapse conduz."));
  else if (x < 0.05) atencao(F("peso zerado. Normal no inicio do treino; teste o caminho com: treino p (ou c, b)."));
  else atencao(F("peso abaixo do limiar: a sinapse ainda nao conduz."));
  proximo(F("deixe o jumper no TP7 e envie: treino p (ou c, b)"));
}

void testeTreino(int n) {
  titulo(F("TP7 · TREINO pelo CD4051"));
  coluna(n, 7);
  float v0 = voltsA0(32);
  v(F("  inicio: "), v0);
  Serial.println(F("  10 pulsos de carga de 33 ms:"));
  float vi = v0, ultima = v0;
  for (uint8_t k = 1; k <= 10; k++) {
    pulso(n, true, 33);
    ultima = voltsA0(16);
    float esp = vcc - (vcc - v0) * exp(-0.033 * k);
    Serial.print(F("   ")); Serial.print(k); Serial.print(F(": ")); Serial.print(ultima, 3);
    Serial.print(F(" V  (esperado ~")); Serial.print(esp, 3); Serial.println(F(" V)"));
  }
  float subida = ultima - vi, espSub = (vcc - v0) * (1 - exp(-0.33));
  Serial.println(F("  10 pulsos de descarga de 33 ms:"));
  float topo = ultima;
  for (uint8_t k = 1; k <= 10; k++) {
    pulso(n, false, 33);
    ultima = voltsA0(16);
    float esp = topo * exp(-0.033 * k);
    Serial.print(F("   ")); Serial.print(k); Serial.print(F(": ")); Serial.print(ultima, 3);
    Serial.print(F(" V  (esperado ~")); Serial.print(esp, 3); Serial.println(F(" V)"));
  }
  float descida = topo - ultima, espDes = topo * (1 - exp(-0.33));
  Serial.println(F("  esperando 3 s com a chave aberta (vazamento):"));
  delay(3000);
  float depois = voltsA0(16);
  Serial.print(F("   variou ")); Serial.print((depois - ultima) * 1000, 0); Serial.println(F(" mV"));

  if (subida < 0.02 && descida < 0.02) {
    falha(F("o peso nao mudou: o pulso nao chega ao capacitor."));
    dica(F("CD4051: pino 16 no 5V, pinos 7 e 8 no GND, pino 9 (C) no GND."));
    dica(F("D4 no pino 3 (COM), D12 no 11 (A), D11 no 10 (B), D8 no 6 (INH)."));
    dica(F("canal certo: X0 = pino 13 (passaro), X1 = pino 14 (cano), X2 = pino 15 (bias), cada um no seu RW 1M."));
    dica(F("se W_P/W_C/W_B ainda estiverem ligados no 5V ou no trimpot (Etapa 1), o 4051 nao manda."));
  } else if (subida > espSub * 2.5 || descida > espDes * 2.5) {
    falha(F("o peso muda rapido demais.")); dica(F("RW (1M) em curto/ausente ou CW menor que 1 uF."));
  } else if (subida < espSub * 0.4) {
    atencao(F("o peso muda, mas bem mais devagar que o esperado.")); dica(F("RW maior que 1M (ex.: 10M) ou CW maior que 1 uF; ou o canal com resistencia alta."));
  } else ok(F("carga e descarga pelo CD4051 funcionam."));
  if (fabs(depois - ultima) > 0.03) atencao(F("o peso deriva rapido com a chave aberta: fuga alta (capacitor ou 4051)."));
  proximo(F("se o treino esta ok, carregue o passaro ('carregar p 1500'), tire o jumper e rode 'rapido' de novo."));
}

void cmdCarregar(int n, long ms) {
  if (ms < 1) ms = 1;
  if (ms > 10000) ms = 10000;
  pulso(n, true, ms);
  Serial.print(F("  carregou ")); Serial.print(NOME[n]); Serial.print(F(" por ")); Serial.print(ms); Serial.println(F(" ms"));
}
void cmdZerar(int n) {
  pulso(n, false, 5000);
  Serial.print(F("  ")); Serial.print(NOME[n]); Serial.println(F(" descarregado (5 s)"));
}

void ajuda() {
  Serial.println(F("\nDepuracao do neuronio. Comece por: rapido   (veja os pontos com: mapa)"));
  Serial.println(F("  rapido | vref (TP1) | soma (TP2) | membrana (TP3) | spike (TP4)"));
  Serial.println(F("  pwm p|c|b (TP5) | filtro p|c|b (TP6) | peso p|c|b (TP7) | treino p|c|b (TP7)"));
  Serial.println(F("  carregar p|c|b <ms> | zerar p|c|b | vcc | mapa | ajuda"));
}

// ---------- serial ----------
char linha[40];
uint8_t len = 0;

void executar(char *s) {
  while (*s == ' ') s++;
  for (char *p = s; *p; p++) if (*p >= 'A' && *p <= 'Z') *p += 32;
  char *arg = strchr(s, ' ');
  if (arg) { *arg = 0; arg++; }
  int n = arg ? sinapse(arg) : -1;
  vcc = lerVcc();

  if (!strcmp(s, "rapido")) testeRapido();
  else if (!strcmp(s, "vref")) testeVref();
  else if (!strcmp(s, "soma")) testeSoma();
  else if (!strcmp(s, "membrana")) testeMembrana();
  else if (!strcmp(s, "spike")) testeSpike();
  else if (!strcmp(s, "vcc")) { v(F("  VCC estimado pela referencia interna (+-10 %): "), vcc); }
  else if (!strcmp(s, "ajuda")) ajuda();
  else if (!strcmp(s, "mapa")) mapa();
  else if (n < 0 && (!strcmp(s, "pwm") || !strcmp(s, "filtro") || !strcmp(s, "peso") || !strcmp(s, "treino") || !strcmp(s, "carregar") || !strcmp(s, "zerar")))
    Serial.println(F("  falta a sinapse: p, c ou b (ex.: peso p)"));
  else if (!strcmp(s, "pwm")) testePwm(n);
  else if (!strcmp(s, "filtro")) testeFiltro(n);
  else if (!strcmp(s, "peso")) testePeso(n);
  else if (!strcmp(s, "treino")) testeTreino(n);
  else if (!strcmp(s, "carregar")) { char *ms = strchr(arg, ' '); cmdCarregar(n, ms ? atol(ms) : 1000); }
  else if (!strcmp(s, "zerar")) cmdZerar(n);
  else { Serial.print(F("  comando desconhecido: ")); Serial.println(s); ajuda(); }
}

void setup() {
  pinMode(PIN_INH, OUTPUT); digitalWrite(PIN_INH, HIGH);
  pinMode(PIN_ERR, OUTPUT); pinMode(PIN_A, OUTPUT); pinMode(PIN_B, OUTPUT);
  pinMode(PIN_SPIKE, INPUT);
  pinMode(9, OUTPUT); pinMode(10, OUTPUT); pinMode(5, OUTPUT);
  TCCR1A = _BV(COM1A1) | _BV(COM1B1) | _BV(WGM11) | _BV(WGM10);
  TCCR1B = _BV(WGM12) | _BV(CS10);
  TCCR3A = _BV(COM3A1) | _BV(WGM31) | _BV(WGM30);
  TCCR3B = _BV(WGM32) | _BV(CS30);
  modoJogo();
  DIDR0 |= _BV(ADC7D);                  // A0 so analogico (menos fuga no ponto medido)
  attachInterrupt(digitalPinToInterrupt(PIN_SPIKE), onSpike, RISING);
  Serial.begin(115200);
  while (!Serial && millis() < 4000) {}
  ajuda();
}

void loop() {
  while (Serial.available()) {
    char c = Serial.read();
    if (c == '\n' || c == '\r') {
      if (len) { linha[len] = 0; executar(linha); len = 0; }
    } else if (len < sizeof(linha) - 1) linha[len++] = c;
  }
}
