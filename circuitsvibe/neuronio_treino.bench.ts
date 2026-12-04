import { bench, Part, VoltageSource, Resistor, Capacitor, ArduinoUno, NMOS, PMOS } from 'circuitsvibe';

// Neuronio integra-e-dispara com 3 sinapses 2N7000 (inferencia por Kirchhoff).
// LM358 representa o LM324 (mesmo nucleo, catalogo nao tem o LM324).
// As entradas PWM filtradas aparecem como tensoes medias (Vmedia = 5 V * duty).
// Versao 2: os gates vao tambem ao A2/A1/A0 e o firmware usa a regra de treino do jogo
// (le o gate e dosa o pulso para o peso andar um passo fixo em volts).
export default bench('neuronio_treino', (tb) => {
  const vcc = tb.add('VCC', new VoltageSource(5));
  vcc.pin('-').connect(tb.gnd);

  // Vref = 5 * 1k / 3.2k, bufferizado
  const rt = tb.add('RT', new Resistor('2.2k'));
  const rb = tb.add('RB', new Resistor('1k'));
  const u3 = tb.add('U3', Part('LM358'));
  rt.pin('1').connect(vcc.pin('+'));
  rt.pin('2').connect(rb.pin('1'));
  rb.pin('2').connect(tb.gnd);
  u3.pin('inp').connect(rt.pin('2'));
  u3.pin('inn').connect(u3.pin('out'));
  u3.pin('v+').connect(vcc.pin('+'));
  u3.pin('v-').connect(tb.gnd);
  tb.name('vref', u3.pin('out'));

  // Integrador (membrana)
  const u1 = tb.add('U1', Part('LM358'));
  const cm = tb.add('CM', new Capacitor('100n'));
  const dcl = tb.add('DCL', Part('1N4007'));
  u1.pin('v+').connect(vcc.pin('+'));
  u1.pin('v-').connect(tb.gnd);
  u1.pin('inp').connect(u3.pin('out'));
  cm.pin('1').connect(u1.pin('inn'));
  cm.pin('2').connect(u1.pin('out'));
  dcl.pin('anode').connect(u1.pin('inn'));
  dcl.pin('cathode').connect(u1.pin('out'));
  // vazamento da membrana (leaky integrate-and-fire): da ao integrador um caminho DC
  const rlk = tb.add('RLK', new Resistor('7M')); // 7 x 1M em serie (kit)
  rlk.pin('1').connect(u1.pin('inn'));
  rlk.pin('2').connect(u1.pin('out'));
  tb.name('soma', u1.pin('inn'));
  tb.name('membrana', u1.pin('out'));

  // Arduino: PWM (media, como depois do filtro de 1 uF), treino e contagem de spikes
  const mcu = tb.add('MCU', new ArduinoUno({ firmware: './neuronio_treino.fw.ts', pwm: 'average' }));
  mcu.pin('5V').connect(vcc.pin('+'));
  mcu.pin('GND').connect(tb.gnd);

  // Sinapse: PWM -> 10k -> (1k a Vref) -> dreno 2N7000 -> no de soma.
  // Peso: CW 1 uF no gate, carregado pelo pino de erro (D4) atraves de uma
  // porta de transmissao CMOS (o canal do CD4051) e de RW 1M.
  const sinapse = (n: string, pwmPin: string, en: string, enn: string, adc: string) => {
    const ri = tb.add('RI' + n, new Resistor('10k'));
    const rr = tb.add('RR' + n, new Resistor('1k'));
    const m = tb.add('M' + n, Part('2N7000'));
    const rw = tb.add('RW' + n, new Resistor('1M'));
    const cw = tb.add('CW' + n, new Capacitor('1u'));
    const sn = tb.add('SN' + n, new NMOS({ vto: 1, kp: '2m', bulkPin: true }));
    const sp = tb.add('SP' + n, new PMOS({ vto: -1, kp: '2m', bulkPin: true }));
    ri.pin('1').connect(mcu.pin(pwmPin));
    ri.pin('2').connect(rr.pin('1'));
    rr.pin('2').connect(u3.pin('out'));
    m.pin('d').connect(ri.pin('2'));
    m.pin('s').connect(u1.pin('inn'));
    rw.pin('2').connect(m.pin('g'));
    cw.pin('1').connect(m.pin('g'));
    cw.pin('2').connect(tb.gnd);
    sn.pin('d').connect(mcu.pin('D4'));
    sp.pin('d').connect(mcu.pin('D4'));
    sn.pin('s').connect(rw.pin('1'));
    sp.pin('s').connect(rw.pin('1'));
    sn.pin('g').connect(mcu.pin(en));
    sp.pin('g').connect(mcu.pin(enn));
    sn.pin('b').connect(tb.gnd);
    sp.pin('b').connect(vcc.pin('+'));
    m.pin('g').connect(mcu.pin(adc));   // leitura do peso pelo ADC
    tb.name('W' + n, m.pin('g'));
  };
  sinapse('P', 'D9', 'D6', 'D11', 'A2');
  sinapse('C', 'D10', 'D7', 'D12', 'A1');
  sinapse('B', 'D5', 'D8', 'D13', 'A0');

  // Comparador com realimentacao positiva acoplada por capacitor (CPF + RPF):
  // sem laco positivo em DC, mas cada disparo gera um pulso de largura ~ (RPF+RH1)*CPF
  // e, na descida, um periodo refratario.
  const u2 = tb.add('U2', Part('LM358'));
  const rh1 = tb.add('RH1', new Resistor('1k'));
  const rpf = tb.add('RPF', new Resistor('2.2k'));
  const cpf = tb.add('CPF', new Capacitor('100n'));
  const drs = tb.add('DRS', Part('1N4007'));
  const rrs = tb.add('RRS', new Resistor('2.2k'));
  u2.pin('v+').connect(vcc.pin('+'));
  u2.pin('v-').connect(tb.gnd);
  u2.pin('inn').connect(u3.pin('out'));
  rh1.pin('1').connect(u1.pin('out'));
  rh1.pin('2').connect(u2.pin('inp'));
  cpf.pin('1').connect(u2.pin('inp'));
  cpf.pin('2').connect(rpf.pin('1'));
  rpf.pin('2').connect(u2.pin('out'));
  drs.pin('anode').connect(u2.pin('out'));
  drs.pin('cathode').connect(rrs.pin('1'));
  rrs.pin('2').connect(u1.pin('inn'));
  tb.name('spike', u2.pin('out'));

  // spike -> D2 (interrupcao)
  const rsp = tb.add('RSP', new Resistor('1k'));
  rsp.pin('1').connect(u2.pin('out'));
  rsp.pin('2').connect(mcu.pin('D2'));


  const run = tb.expect.tran({ tstop: '3.4', maxStep: '20u' });
  run.serial('MCU').toMatch(/R0=0\b/);                      // pesos zerados: a sinapse nao conduz
  run.serial('MCU').toMatch(/R1=[1-9]\d*/);                 // depois das mortes que sobem o peso: dispara
  run.serial('MCU').toMatch(/R2=0\b/);                      // depois das mortes que descem o peso: para
  run.serial('MCU').toContain('PASSO OK');                  // cada passo andou o que a regra pediu (15 %)
  run.serial('MCU').toMatch(/vida0_mV=(1[7-9]\d|2[0-2]\d|230)\b/);   // bias: passo cheio de 0,2 V
  run.serial('MCU').toMatch(/vida3_mV=(4[3-9]|5[0-7])\b/);              // bias: 25 % do passo depois de 3 canos
  run.probe('membrana').toStayBelow(2.0, { from: '1m' });
  run.probe('WP').toStayBelow(4.7);                         // o peso respeita o teto de 4,6 V
});
