//
// Escenario de simulación del proyecto: parámetros, resultados y la
// función que monta la red, la simula y devuelve los resultados.
//
// Planificación y simulación de redes. Curso 2026-2027
//

#ifndef ESCENARIO_H
#define ESCENARIO_H

#include "ns3/core-module.h"
#include "ns3/network-module.h"

using namespace ns3;

class Validador;

// Constantes del escenario (condiciones invariantes)
const uint32_t NUM_VIVIENDAS   = 10;
const uint32_t PERSONAS_MAX    = 4;
const char *const TASA_ACCESO   = "1Gbps";    // enlace de cada persona al conmutador
const char *const TASA_INTERNET = "100Gbps";  // salida del router hacia Internet
const char *const RETARDO_INET  = "30ms";     // retardo medio de Internet
const uint32_t TAM_TRAMA       = 1500;        // octetos (MTU Ethernet)

const uint16_t PUERTO_VOIP     = 5000;
const uint16_t PUERTO_VIDEO    = 6000;
const uint16_t PUERTO_TCP      = 7000;

// VoIP G.711: 160 octetos de audio + 12 de cabecera RTP cada 20 ms
// (172 octetos de carga UDP; con UDP e IP, 200 octetos en el nivel de red)
const uint32_t TAM_VOIP        = 172;
const char *const TASA_VOIP     = "68800bps";  // 172 · 8 bits / 20 ms
// Vídeo: paquetes de 1400 octetos
const uint32_t TAM_VIDEO       = 1400;
// TCP: MSS 1460 octetos
const uint32_t TAM_TCP         = 1460;
// Marcado ToS del tráfico de tiempo real: 0x10 = "minimizar retardo"
// (RFC 1349), que pfifo_fast asigna a su banda de mayor prioridad.
// El tráfico TCP va sin marcar (0x00, mejor esfuerzo).
const uint8_t  TOS_TIEMPO_REAL = 0x10;

// Parámetros de una simulación (factores de control)
struct Parametros
{
  DataRate    capacidadSR = DataRate ("1Gbps");      // C_SR
  std::string tipoCola    = "ns3::FifoQueueDisc";    // disciplina de cola
  double      buferMs     = 100;                     // B (ms de cola a C_SR)
  uint32_t    personas    = PERSONAS_MAX;            // personas por vivienda
  DataRate    tasaVideo   = DataRate ("4Mbps");
  double      tOnVoip     = 1.0;                     // media exponencial (s)
  double      tOffVoip    = 1.35;                    // media exponencial (s)
  Time        tSim        = Time ("40s");
  Time        tCalent     = Time ("10s");            // periodo transitorio
  bool        pcap        = false;                   // genera trazas .pcap
};

// Métricas de una clase de tráfico UDP
struct MetricasUdp
{
  double retardoMedio = 0;   // ms
  double retardo95    = 0;   // ms: retardo máximo del 95 % de los paquetes
  double jitterMedio  = 0;   // ms
  double perdidas     = 0;   // %
};

// Resultados de una simulación
struct Resultado
{
  uint32_t    llamadas  = 0;
  uint32_t    videos    = 0;
  uint32_t    descargas = 0;
  uint32_t    tamCola   = 0;      // paquetes de la cola del router
  MetricasUdp vozBajada;
  MetricasUdp vozSubida;
  MetricasUdp video;
  double      goodput   = 0;      // Mbps, agregado de las descargas
  uint64_t    descartesRouter     = 0;  // cola del router hacia el conmutador
  uint64_t    descartesConmutador = 0;  // cola del conmutador hacia el router
};

// Monta el escenario con los parámetros dados, lo simula y devuelve los
// resultados. Si se le pasa un validador, este conecta sus trazas de
// comprobación antes de simular.
Resultado Escenario (const Parametros &par, Validador *validador = nullptr);

#endif // ESCENARIO_H
