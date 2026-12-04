import { pinMode, digitalWrite, analogWrite, analogRead, attachInterrupt, digitalPinToInterrupt, delay, delayMicroseconds,
  Serial, INPUT, OUTPUT, HIGH, LOW, RISING, A0, A1, A2 } from 'circuitsvibe/arduino';

// Mesma regra de treino do neuronio_flappy.ino (versao validada na bancada real):
// o Arduino le o gate e dosa o pulso para o peso andar um passo fixo em VOLTS.
// Passaro e cano sobem com o passo cheio e descem com metade; a correcao encolhe
// depois de vidas longas (piso de 25 %). O bias e inibitorio.
// O decodificador do CD4051 (A, B, INH) fica no firmware: cada canal tem um pino
// de habilitacao (EN) e o seu inverso (/EN) para a porta de transmissao CMOS.
const EN = [6, 7, 8];          // canal 0 passaro, 1 cano, 2 bias
const ENN = [11, 12, 13];
const ERR = 4;
const NEUTRO = 77;             // 310,5 / 1023 do firmware real, em 8 bits
const BIAS = 98;               // neutro + 8 % de duty: bias inibitorio
const ETA = 0.40, KAPPA = 0.5, FLOOR_SC = 0.25, WMAX = 4.6;
const TAU = [1.063, 1.109, 1.067];   // constantes medidas na bancada real (o firmware real usa estas)
const VCC = 5.0;
const NOME = ['passaro', 'cano', 'bias'];

let spikes = 0;
function onSpike() { spikes++; }
let adc: number[] = [];
let piorErroMv = 0, piorErroPct = 0, passos = 0;

function canal(n: number) {           // n = -1 desliga todos (INH)
  for (let i = 0; i < 3; i++) {
    digitalWrite(EN[i], i === n ? HIGH : LOW);
    digitalWrite(ENN[i], i === n ? LOW : HIGH);
  }
}

function gate(i: number): number {
  let s = 0;
  for (let k = 0; k < 16; k++) s += analogRead(adc[i]);
  return s / 16 * VCC / 1024;
}

async function pulso(i: number, carrega: boolean, us: number) {
  digitalWrite(ERR, carrega ? HIGH : LOW);
  canal(i);
  await delayMicroseconds(Math.round(us));
  canal(-1);
}

// Uma morte: causa +1 embaixo, -1 em cima; yb, yg em 0..1; canos da vida
async function treina(causa: number, yb: number, yg: number, canos: number) {
  const x = [0.5 - yb, yg - 0.5, -0.5];
  const sc = Math.max(FLOOR_SC, 1 / (1 + canos));
  for (let i = 0; i < 3; i++) {
    const g = gate(i);
    let d = ETA * causa * x[i];
    if (i === 2) d *= sc;
    else if (d < 0) d *= KAPPA * sc;
    const alvo = Math.min(WMAX, Math.max(0, g + d));
    const dv = alvo - g;
    if (Math.abs(dv) < 0.002 || (dv < 0 && g < 0.01)) continue;
    let frac = dv > 0 ? 1 - dv / (VCC - g) : 1 + dv / g;
    if (frac < 0.02) frac = 0.02;
    const us = Math.min(2e6, -TAU[i] * Math.log(frac) * 1e6);
    await pulso(i, dv > 0, us);
    await delay(2);
    const real = gate(i) - g;
    const erro = Math.abs(real - dv) * 1000;
    piorErroMv = Math.max(piorErroMv, erro);
    piorErroPct = Math.max(piorErroPct, 100 * Math.abs(real - dv) / Math.abs(dv));
    passos++;
  }
}

// Sonda (igual a do jogo): tudo neutro, o passaro na excitacao maxima, spikes em 250 ms
async function sonda(): Promise<number> {
  analogWrite(9, 0);
  analogWrite(10, NEUTRO);
  analogWrite(5, NEUTRO);
  await delay(30);
  const a = spikes;
  await delay(250);
  const n = (spikes - a) * 4;
  analogWrite(9, NEUTRO);
  analogWrite(5, BIAS);
  return n;
}

function mv(v: number) { return Math.round(v * 1000); }

export async function setup() {
  Serial.begin(115200);
  adc = [A2, A1, A0];
  for (let i = 0; i < 3; i++) { pinMode(EN[i], OUTPUT); pinMode(ENN[i], OUTPUT); }
  pinMode(ERR, OUTPUT);
  canal(-1);
  pinMode(2, INPUT);
  attachInterrupt(digitalPinToInterrupt(2), onSpike, RISING);
  analogWrite(9, NEUTRO);
  analogWrite(10, NEUTRO);
  analogWrite(5, BIAS);
}

export async function loop() {
  await delay(10);
  Serial.println('R0=' + (await sonda()));

  // mortes embaixo com o passaro no chao: o peso do passaro sobe 0,2 V por morte
  let n = 0;
  while (gate(0) < 3.6 && n < 30) { await treina(1, 0, 0.5, 0); n++; }
  Serial.println('SUBIDA mortes=' + n + ' passaro_mV=' + mv(gate(0)));
  Serial.println('R1=' + (await sonda()));

  // mortes embaixo com o passaro no teto: desce 0,1 V por morte (metade do passo)
  n = 0;
  while (gate(0) > 2.0 && n < 30) { await treina(1, 1, 0.5, 0); n++; }
  Serial.println('DESCIDA mortes=' + n + ' passaro_mV=' + mv(gate(0)));
  Serial.println('R2=' + (await sonda()));

  // bias: morte em cima numa vida curta (passo cheio) e numa vida de 3 canos (25 %)
  let b0 = gate(2); await treina(-1, 0.5, 0.5, 0); const d0 = gate(2) - b0;
  b0 = gate(2); await treina(-1, 0.5, 0.5, 3); const d3 = gate(2) - b0;
  Serial.println('BIAS vida0_mV=' + mv(d0) + ' vida3_mV=' + mv(d3));

  Serial.println('PASSOS n=' + passos + ' pior_erro_mV=' + Math.round(piorErroMv) + ' pior_erro_pct=' + Math.round(piorErroPct));
  Serial.println(piorErroPct <= 15 ? 'PASSO OK' : 'PASSO FORA');
  await delay(100000);
}
