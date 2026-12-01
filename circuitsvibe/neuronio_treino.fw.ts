import { pinMode, digitalWrite, analogWrite, attachInterrupt, digitalPinToInterrupt, delay, Serial,
  INPUT, OUTPUT, HIGH, LOW, RISING } from 'circuitsvibe/arduino';

// Mesmo algoritmo do firmware do Leonardo (pulso de treino + sonda), no Uno.
// O decodificador do CD4051 (A, B, INH) fica no firmware: cada canal tem um pino
// de habilitacao (EN) e o seu inverso (/EN) para a porta de transmissao CMOS.
const EN = [6, 7, 8];     // canal 0 passaro, 1 cano, 2 bias
const ENN = [11, 12, 13];
const ERR = 4;
const NEUTRO = 80;        // 80/255 = 31,4 % -> entrada zero (VREF)
const BIAS = 92;          // 36 %

let spikes = 0;
function onSpike() { spikes++; }

function canal(n: number) {           // n = -1 desliga todos (INH)
  for (let i = 0; i < 3; i++) {
    digitalWrite(EN[i], i === n ? HIGH : LOW);
    digitalWrite(ENN[i], i === n ? LOW : HIGH);
  }
}

async function pulso(n: number, carrega: boolean, ms: number) {
  digitalWrite(ERR, carrega ? HIGH : LOW);
  canal(n);
  await delay(ms);
  canal(-1);
}

// Sonda: tudo neutro, a sinapse do passaro na excitacao maxima, conta spikes em 250 ms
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

export async function setup() {
  Serial.begin(115200);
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
  Serial.println('R0=' + (await sonda()));          // pesos zerados
  for (let k = 0; k < 40; k++) await pulso(0, true, 33);   // 40 mortes "embaixo"
  Serial.println('R1=' + (await sonda()));          // depois de carregar
  for (let k = 0; k < 40; k++) await pulso(0, false, 8);   // 40 mortes "em cima"
  Serial.println('R2=' + (await sonda()));          // depois de descarregar
  await delay(100000);
}
