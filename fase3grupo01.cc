//
// Proyecto PSR - Programa principal
//
// Mejora de QoS en red residencial (bufferbloat en el router comunitario).
// El escenario se describe en escenario.cc.
//
// Por defecto el programa hace una simulación del escenario con los
// parámetros indicados por línea de comandos. Con --validar=true no simula
// el escenario, sino que ejecuta las pruebas de verificación y validación
// (clase Validador).
//
// Ejecución (desde la raíz de ns-3, con todos los ficheros de este
// directorio en scratch/fase3grupo01):
//   NS_LOG="Fase3Grupo01=info" ./ns3 run "fase3grupo01 --tipoCola=ns3::FqCoDelQueueDisc"
//   ./ns3 run "fase3grupo01 --pcap=true --tSim=5s --tCalent=1s"
//   ./ns3 run "fase3grupo01 --validar=true"
//   ./ns3 run "fase3grupo01 --validar=true --muestras=5"
//   ./ns3 run "fase3grupo01 --help"
//
// Planificación y simulación de redes. Curso 2026-2027
//

#include "ns3/core-module.h"
#include "ns3/network-module.h"

#include "escenario.h"
#include "validador.h"

using namespace ns3;

NS_LOG_COMPONENT_DEFINE ("Fase3Grupo01");

int main (int argc, char *argv[])
{
  // Parámetros del escenario (factores de control), con sus valores por
  // defecto, que corresponden al escenario de referencia
  Parametros par;
  // Modo validación
  bool        validar        = false;
  uint32_t    muestras       = 1;
  std::string disciplinaVal  = "todas";
  bool        soloValidacion = false;

  // TCP: se usa el control de congestión por defecto de ns-3 (CUBIC, el
  // mismo que Linux), con MSS de 1460 octetos sin opción timestamp (cabe en
  // la MTU de 1500) y búferes de socket como los máximos por defecto de
  // Linux. Con los de ns-3 (128 KB) la ventana de una descarga quedaría
  // limitada a unos 17 Mb/s con 60 ms de RTT, muy por debajo del acceso de
  // 1 Gbps de una persona.
  Config::SetDefault ("ns3::TcpSocket::SegmentSize", UintegerValue (TAM_TCP));
  Config::SetDefault ("ns3::TcpSocketBase::Timestamp", BooleanValue (false));
  Config::SetDefault ("ns3::TcpSocket::SndBufSize", UintegerValue (4194304));
  Config::SetDefault ("ns3::TcpSocket::RcvBufSize", UintegerValue (6291456));

  CommandLine cmd;
  cmd.AddValue ("capacidadSR", "Capacidad del enlace conmutador-router (C_SR)", par.capacidadSR);
  cmd.AddValue ("tipoCola",    "Disciplina de cola del router comunitario "
                               "(ns3::FifoQueueDisc, ns3::PfifoFastQueueDisc, "
                               "ns3::FqCoDelQueueDisc)", par.tipoCola);
  cmd.AddValue ("buferMs",     "Tamaño de la cola del router (ms de cola a C_SR)", par.buferMs);
  cmd.AddValue ("personas",    "Personas por vivienda (1 a 4)", par.personas);
  cmd.AddValue ("tasaVideo",   "Tasa de cada flujo de vídeo", par.tasaVideo);
  cmd.AddValue ("tOnVoip",     "Media del periodo de habla VoIP (s)", par.tOnVoip);
  cmd.AddValue ("tOffVoip",    "Media del periodo de silencio VoIP (s)", par.tOffVoip);
  cmd.AddValue ("tSim",        "Duración de la simulación", par.tSim);
  cmd.AddValue ("tCalent",     "Duración del periodo transitorio (sin medir)", par.tCalent);
  cmd.AddValue ("pcap",        "Genera trazas PCAP de una persona de cada actividad "
                               "de la primera vivienda", par.pcap);
  cmd.AddValue ("validar",     "Ejecuta las pruebas de verificación y validación "
                               "en lugar de la simulación", validar);
  cmd.AddValue ("muestras",    "Validación: simulaciones por disciplina", muestras);
  cmd.AddValue ("disciplinaValidar", "Validación: disciplina a validar (todas o "
                               "una de las de tipoCola)", disciplinaVal);
  cmd.AddValue ("soloValidacion", "Validación: omite las pruebas de verificación",
                soloValidacion);
  cmd.Parse (argc, argv);

  // ------------------------------------------------------------------
  // Modo validación: solo se ejecutan las pruebas
  // ------------------------------------------------------------------
  if (validar)
    {
      LogComponentEnable ("Validador", LOG_LEVEL_INFO);
      Validador validador (par, muestras, disciplinaVal, soloValidacion);
      return validador.Ejecutar () == 0 ? 0 : 1;
    }

  // ------------------------------------------------------------------
  // Simulación del escenario
  // ------------------------------------------------------------------
  NS_LOG_INFO ("C_SR = " << par.capacidadSR << ", cola = " << par.tipoCola
               << ", B = " << par.buferMs << " ms, " << par.personas
               << " personas/vivienda, Tsim = " << par.tSim.GetSeconds () << " s");
  Resultado res = Escenario (par);

  NS_LOG_INFO ("Actividades: " << res.llamadas << " llamadas, " << res.videos
               << " vídeos, " << res.descargas << " descargas; cola del router de "
               << res.tamCola << " paquetes");
  NS_LOG_INFO ("Ventana de medida: [" << par.tCalent.GetSeconds () << " s, "
               << par.tSim.GetSeconds () << " s]");
  if (res.llamadas > 0)
    {
      NS_LOG_INFO ("VoIP  bajada | retardo medio " << res.vozBajada.retardoMedio << " ms"
                   << " | retardo máx. 95 % " << res.vozBajada.retardo95 << " ms"
                   << " | jitter " << res.vozBajada.jitterMedio << " ms"
                   << " | pérdidas " << res.vozBajada.perdidas << " %");
      NS_LOG_INFO ("VoIP  subida | retardo medio " << res.vozSubida.retardoMedio << " ms"
                   << " | retardo máx. 95 % " << res.vozSubida.retardo95 << " ms"
                   << " | jitter " << res.vozSubida.jitterMedio << " ms"
                   << " | pérdidas " << res.vozSubida.perdidas << " %");
    }
  if (res.videos > 0)
    {
      NS_LOG_INFO ("Vídeo bajada | retardo medio " << res.video.retardoMedio << " ms"
                   << " | retardo máx. 95 % " << res.video.retardo95 << " ms"
                   << " | jitter " << res.video.jitterMedio << " ms"
                   << " | pérdidas " << res.video.perdidas << " %");
    }
  if (res.descargas > 0)
    {
      NS_LOG_INFO ("Descargas TCP | goodput agregado " << res.goodput << " Mbps"
                   << " | por descarga " << res.goodput / res.descargas << " Mbps");
    }
  NS_LOG_INFO ("Cola del router hacia el conmutador (tráfico descendente): "
               << res.descartesRouter << " paquetes descartados");
  NS_LOG_INFO ("Cola del conmutador hacia el router (tráfico ascendente): "
               << res.descartesConmutador << " paquetes descartados");
  return 0;
}
