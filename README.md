# Neurônio analógico que aprende a jogar Flappy Bird

Um único neurônio feito com um LM324, três MOSFETs 2N7000, capacitores e resistores joga Flappy Bird e aprende sozinho, enquanto joga. A inferência e a memória dos pesos acontecem no circuito analógico: as sinapses somam correntes num nó (lei de Kirchhoff), a membrana integra, o comparador dispara e cada peso fica guardado como tensão num capacitor. O Arduino só traduz o jogo em sinais elétricos e aplica os pulsos de treino quando o pássaro morre.

## Como funciona

```mermaid
flowchart LR
  J[Jogo no navegador] -- alturas via USB --> A[Arduino Leonardo]
  A -- PWM filtrado --> S[3 sinapses 2N7000]
  S -- soma de correntes --> M[Membrana: integrador LM324]
  M --> C[Comparador com período refratário]
  C -- spike --> A
  A -- "F" = bater asa --> J
  J -- causa da morte --> A
  A -- pulso de treino via CD4051 --> W[Capacitores de peso]
  W --> S
```

**Entradas.** O navegador manda, a cada quadro, a altura do pássaro e a do centro do próximo vão. O Arduino converte cada uma em PWM de 15,6 kHz, e um filtro RC transforma o PWM numa tensão média. Duty de 31 % equivale a entrada zero (a tensão de referência, VREF ≈ 1,56 V). Abaixo disso a sinapse excita, acima inibe. A altura do cano entra invertida, e uma terceira sinapse com entrada fixa faz o papel de bias.

**Sinapses.** Cada sinapse é um 2N7000 usado como resistor variável entre a entrada e o nó de soma. O gate fica ligado a um capacitor de poliéster de 1 µF: a tensão nesse capacitor é o peso. Quanto mais carregado, mais o MOSFET conduz e mais corrente aquela entrada injeta na soma.

**Neurônio.** O nó de soma é a entrada de um integrador (a membrana), com um resistor de 7 MΩ em paralelo que faz o neurônio "esquecer" devagar (*leaky integrate-and-fire*). Quando a membrana cruza o limiar, o comparador dispara um spike, que descarrega a membrana por um diodo. Um capacitor na realimentação positiva do comparador define a largura do spike e cria um período refratário.

**Aprendizado.** A regra é a do perceptron, aplicada no instante da morte:

- morreu **embaixo** (chão ou cano de baixo): deveria ter batido asa, erro = +1;
- morreu **em cima** (teto ou cano de cima): bateu asa demais, erro = −1.

Para cada sinapse, o Arduino escolhe o canal no CD4051 e liga o capacitor de peso ao pino de erro por um resistor de 1 MΩ. A direção do pulso é o sinal de erro × entrada, e a duração é proporcional ao tamanho da entrada: 33 ms para carregar e 25 % disso para descarregar.

## Estrutura do repositório

| Arquivo | O que é |
|---|---|
| `neuronio_flappy.ino` | Firmware do Arduino Leonardo |
| `neuronio-flappy.html` | Jogo e painel de acompanhamento (abre no navegador) |
| `Neurônio analógico para Flappy Bird · esquemático.html` | Esquemático de montagem com lista de componentes e pinagens |
| `circuitsvibe/neuronio_treino.bench.ts` | Bancada de simulação do circuito completo, com treino |
| `circuitsvibe/neuronio_treino.fw.ts` | Firmware usado na simulação |
| `circuitsvibe/neuronio_treino.circuit.json` | Documento do circuito para importar no CircuitsVibe |
| `circuitsvibe/neuronio-treino-link.html` | Link para abrir a simulação no navegador |

## Componentes

| Componente | Qtd | Função |
|---|---|---|
| LM324N | 1 | VREF, integrador, comparador (o quarto ampop fica sem uso) |
| 2N7000 | 3 | Sinapses (escolha os de limiar mais baixo) |
| CD4051 | 1 | Seleção da sinapse no treino |
| 1N4007 | 2 | Grampo da membrana e reset |
| Capacitor de poliéster 1 µF | 3 | Memória dos pesos |
| Capacitor eletrolítico 1 µF | 3 | Filtros do PWM |
| Capacitor cerâmico 100 nF | 4 | Membrana, refratário e desacoplamento |
| Resistor 10 kΩ | 4 | Entradas das sinapses e pull-up do INH |
| Resistor 1 kΩ | 6 | Divisores das sinapses, VREF, comparador e saída do spike |
| Resistor 2,2 kΩ | 3 | VREF, refratário e reset |
| Resistor 1 MΩ | 10 | Resistores de treino (3) e vazamento da membrana (7 em série) |
| Trimpot 3296W | 1 | Peso fixo do bias, só para o teste com pesos fixos |
| Arduino Leonardo | 1 | Ponte entre o jogo e o circuito |

O esquemático completo, com a pinagem do LM324 e do CD4051 e a ordem de montagem, está no arquivo HTML do esquemático.

## Ligações do Arduino

| Pino | Função |
|---|---|
| D9 | PWM da altura do pássaro (Timer1) |
| D10 | PWM da altura do cano, invertida (Timer1) |
| D5 | PWM fixo do bias, 36 % (Timer3) |
| D7 | Entrada do spike (interrupção) |
| D4 | Pino de erro do treino → CD4051 COM |
| D12, D11 | Seleção do canal → CD4051 A e B |
| D8 | INH do CD4051, ativo em nível baixo |

## Como rodar

1. **Firmware.** A IDE do Arduino exige que o `.ino` fique numa pasta com o mesmo nome: coloque-o em `neuronio_flappy/neuronio_flappy.ino`, escolha a placa *Arduino Leonardo* e grave.
2. **Feche o Monitor Serial**, que ocupa a porta.
3. **Jogo.** Abra o `neuronio-flappy.html` no Chrome ou no Edge, no computador. A conexão usa WebSerial, que não existe no Firefox nem no celular.
4. Clique em **Conectar Arduino** e escolha a porta do Leonardo.

O botão **Modo teste sem Arduino** roda o jogo com um neurônio de software simples, útil para conferir a página sem o hardware.

### O painel

- **Sonda dos pesos:** depois de cada morte, o Arduino zera as entradas e excita uma sinapse por vez, contando spikes por 250 ms. A taxa cresce com a condutância do MOSFET, então mostra o peso sem tocar no capacitor.
- **Pulsos manuais:** carregam ou descarregam uma sinapse específica, para testar o caminho do treino.
- **Zerar pesos:** descarrega os três capacitores (cerca de 10 s), para começar o aprendizado do zero.
- **Exportar CSV:** salva vida, tempo, canos, causa da morte e as taxas da sonda.

### Protocolo serial

| Direção | Mensagem | Significado |
|---|---|---|
| navegador → Arduino | `S <yb> <yg>` | Alturas do pássaro e do vão, de 0 a 1000 |
| navegador → Arduino | `D <c> <yb> <yg>` | Morte: `c = 1` embaixo, `c = -1` em cima |
| navegador → Arduino | `T <0\|1>` | Desliga ou liga o treino |
| navegador → Arduino | `P <ms>` | Duração do pulso de carga |
| navegador → Arduino | `Z` | Zera os pesos |
| navegador → Arduino | `Q` | Roda a sonda dos pesos |
| navegador → Arduino | `M <i> <s> <ms>` | Pulso manual na sinapse `i`, `s = 1` carrega |
| Arduino → navegador | `F` | Spike: bater asa |
| Arduino → navegador | `K` | Treino da morte concluído |
| Arduino → navegador | `Q <base> <pássaro> <cano> <bias>` | Taxas da sonda em Hz |
| Arduino → navegador | `L <texto>` | Log |

## Simulação

O circuito foi verificado no [CircuitsVibe](https://circuitsvibe.com). Para rodar a bancada localmente (Node 20 ou mais novo):

```bash
cd circuitsvibe
npx circuitsvibe verify neuronio_treino.bench.ts
```

A bancada parte dos pesos zerados, aplica 40 pulsos de carga e depois 40 de descarga na sinapse do pássaro, medindo com a mesma sonda do firmware:

| Momento | Sonda do pássaro |
|---|---|
| Pesos zerados | 0 Hz |
| Depois de 40 pulsos de carga de 33 ms | 1336 Hz |
| Depois de 40 pulsos de descarga de 8 ms | 0 Hz |

Adaptações do modelo: o LM358 representa o LM324 (mesmo núcleo), o Arduino Uno representa o Leonardo, o PWM entra como tensão média e cada canal do CD4051 é uma porta de transmissão CMOS com a decodificação feita no firmware. O modelo do 2N7000 no catálogo é estimado e não tem região sublimiar.

## Observações

- **O começo é lento.** A fonte de cada 2N7000 fica no nó de soma, em VREF, então um peso só começa a contar quando o gate passa de VREF + limiar, perto de 3,3 V. Partindo do zero, são dezenas de mortes até o primeiro flap.
- **Os pesos vazam.** Em horas, a fuga das chaves e dos capacitores faz os pesos derivarem. Quando ele joga bem, não morre, não treina e os pesos derivam até ele errar e reaprender.
- **Os capacitores de peso precisam ser de filme.** Cerâmicos de alta capacitância e eletrolíticos vazam demais para guardar o peso por horas.