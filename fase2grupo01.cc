//
// Proyecto PSR - Escenario de simulación
//
// Mejora de QoS en red residencial (bufferbloat en el router comunitario)
//
// Topología (bloque de 5 plantas, 2 viviendas por planta, hasta 4 personas
// por vivienda):
//
//   persona 0 ─┐
//   persona 1 ─┤  1 Gbps           C_SR (1 - 5 Gbps)              100 Gbps, 30 ms
//      ...     ├──[conmutador]─────────────[router comunitario]──┬── servidor VoIP
//   persona N ─┘  comunitario      (QueueDisc en la interfaz     ├── servidor vídeo
//                 (BridgeNetDevice) hacia el conmutador)         └── servidor descargas
//
// - Cada persona realiza una actividad según su posición en la vivienda:
//   1ª llamada VoIP (ambos sentidos), 2ª vídeo, 3ª descarga TCP, 4ª vídeo.
// - El ISP no se modela: el retardo medio de Internet (30 ms) se incluye en
//   los enlaces router - servidores.
// - El cuello de botella es el enlace conmutador - router (C_SR).
// - El conmutador es el del profesor, adaptado a enlaces full-dúplex
//   (conmutador.h / conmutador.cc).
//
// Ejecución (desde la raíz de ns-3, con fase2grupo01.cc, conmutador.h/.cc y
// observador.h/.cc en scratch/proyecto):
//   NS_LOG='Fase2Grupo01=info|prefix_time' ./ns3 run "fase2grupo01 --capacidadSR=1Gbps --tipoCola=ns3::FqCoDelQueueDisc"
//   ./ns3 run "fase2grupo01 --help"
//
// Planificación y simulación de redes. Curso 2026-2027
//

#include "ns3/core-module.h"
#include "ns3/network-module.h"
#include "ns3/internet-module.h"
#include "ns3/point-to-point-module.h"
#include "ns3/applications-module.h"
#include "ns3/traffic-control-module.h"
#include "ns3/stats-module.h"

#include "conmutador.h"
#include "observador.h"

#include <algorithm>
#include <cmath>

using namespace ns3;

NS_LOG_COMPONENT_DEFINE ("Fase2Grupo01");

// Constantes del escenario (condiciones invariantes)
const uint32_t NUM_VIVIENDAS  = 10;
const uint32_t PERSONAS_MAX   = 4;
const char *   TASA_ACCESO    = "1Gbps";    // enlace de cada persona al conmutador
const char *   TASA_INTERNET  = "100Gbps";  // salida del router hacia Internet
const char *   RETARDO_INET   = "30ms";     // retardo medio de Internet
const uint32_t TAM_TRAMA      = 1500;       // octetos (MTU Ethernet)

const uint16_t PUERTO_VOIP    = 5000;
const uint16_t PUERTO_VIDEO   = 6000;
const uint16_t PUERTO_TCP     = 7000;

// VoIP G.711: 160 octetos de audio + 12 de cabecera RTP cada 20 ms
// (172 octetos de carga UDP; con UDP e IP, 200 octetos en el nivel de red)
const uint32_t TAM_VOIP       = 172;
const char *   TASA_VOIP      = "68800bps";  // 172 · 8 bits / 20 ms
// Vídeo: paquetes de 1400 octetos
const uint32_t TAM_VIDEO      = 1400;
// TCP: MSS 1460 octetos
const uint32_t TAM_TCP        = 1460;
// Marcado ToS del tráfico de tiempo real: 0x10 = "minimizar retardo"
// (RFC 1349), que pfifo_fast asigna a su banda de mayor prioridad.
// El tráfico TCP va sin marcar (0x00, mejor esfuerzo).
const uint8_t  TOS_TIEMPO_REAL = 0x10;

// Actividad de cada persona según su posición dentro de la vivienda:
//   persona 0: llamada VoIP, personas 1 y 3: vídeo, persona 2: descarga TCP


int main (int argc, char *argv[])
{
  // ------------------------------------------------------------------
  // Parámetros por línea de comandos (factores de control)
  // ------------------------------------------------------------------
  DataRate    capacidadSR ("1Gbps");                 // C_SR
  std::string tipoCola    = "ns3::FifoQueueDisc";    // disciplina de cola
  double      buferMs     = 100;                     // B (ms de cola a C_SR)
  uint32_t    personas    = PERSONAS_MAX;            // personas por vivienda
  DataRate    tasaVideo   ("4Mbps");
  double      tOnVoip     = 1.0;                     // media exponencial (s)
  double      tOffVoip    = 1.35;                    // media exponencial (s)
  Time        tSim        ("40s");
  Time        tCalent     ("10s");                   // periodo transitorio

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
  cmd.AddValue ("capacidadSR", "Capacidad del enlace conmutador-router (C_SR)", capacidadSR);
  cmd.AddValue ("tipoCola",    "Disciplina de cola del router comunitario "
                               "(ns3::FifoQueueDisc, ns3::PfifoFastQueueDisc, "
                               "ns3::FqCoDelQueueDisc)", tipoCola);
  cmd.AddValue ("buferMs",     "Tamaño de la cola del router (ms de cola a C_SR)", buferMs);
  cmd.AddValue ("personas",    "Personas por vivienda (1 a 4)", personas);
  cmd.AddValue ("tasaVideo",   "Tasa de cada flujo de vídeo", tasaVideo);
  cmd.AddValue ("tOnVoip",     "Media del periodo de habla VoIP (s)", tOnVoip);
  cmd.AddValue ("tOffVoip",    "Media del periodo de silencio VoIP (s)", tOffVoip);
  cmd.AddValue ("tSim",        "Duración de la simulación", tSim);
  cmd.AddValue ("tCalent",     "Duración del periodo transitorio (sin medir)", tCalent);
  cmd.Parse (argc, argv);

  personas = std::max (1u, std::min (personas, PERSONAS_MAX));
  const uint32_t numClientes = NUM_VIVIENDAS * personas;

  // Búfer en paquetes equivalente a buferMs de cola servida a C_SR
  uint32_t tamCola = std::max (1.0, std::round (buferMs / 1000.0
                                                * capacidadSR.GetBitRate ()
                                                / (TAM_TRAMA * 8)));

  NS_LOG_INFO ("C_SR = " << capacidadSR << ", cola = " << tipoCola
               << " (" << buferMs << " ms = " << tamCola << " p), "
               << personas << " personas/vivienda (" << numClientes << " usuarios)"
               << ", Tsim = " << tSim.GetSeconds () << " s");

  // ------------------------------------------------------------------
  // Nodos
  // ------------------------------------------------------------------
  // Persona k de la vivienda v: nodo v * personas + k
  NodeContainer   c_clientes (numClientes);
  Ptr<Conmutador> n_conm      = CreateObject<Conmutador> ();
  Ptr<Node>       n_routerCom = CreateObject<Node> ();
  NodeContainer   c_servidores (3);
  Ptr<Node> n_srvVoip  = c_servidores.Get (0);
  Ptr<Node> n_srvVideo = c_servidores.Get (1);
  Ptr<Node> n_srvTcp   = c_servidores.Get (2);

  // ------------------------------------------------------------------
  // Red comunitaria: personas y router conectados al conmutador
  // ------------------------------------------------------------------
  NetDeviceContainer c_dispClientes = n_conm->Add (c_clientes, DataRate (TASA_ACCESO));
  Ptr<NetDevice> d_routerLan    = n_conm->Add (n_routerCom, capacidadSR).Get (0);
  Ptr<NetDevice> d_conmUplink   = n_conm->UltimoPuerto ();

  // ------------------------------------------------------------------
  // Enlaces router comunitario - servidores (P2P, 100 Gbps, 30 ms)
  // ------------------------------------------------------------------
  PointToPointHelper h_inet;
  h_inet.SetDeviceAttribute ("DataRate", DataRateValue (DataRate (TASA_INTERNET)));
  h_inet.SetChannelAttribute ("Delay", TimeValue (Time (RETARDO_INET)));
  NetDeviceContainer c_enlaceVoip  = h_inet.Install (n_routerCom, n_srvVoip);
  NetDeviceContainer c_enlaceVideo = h_inet.Install (n_routerCom, n_srvVideo);
  NetDeviceContainer c_enlaceTcp   = h_inet.Install (n_routerCom, n_srvTcp);

  // ------------------------------------------------------------------
  // Pila de protocolos (todos salvo el conmutador)
  // ------------------------------------------------------------------
  InternetStackHelper h_pila;
  h_pila.SetIpv6StackInstall (false);
  h_pila.Install (c_clientes);
  h_pila.Install (n_routerCom);
  h_pila.Install (c_servidores);

  // ------------------------------------------------------------------
  // Control de tráfico: disciplina evaluada en la interfaz del router
  // hacia el conmutador (tráfico descendente). Se instala igual que la
  // FifoQueueDisc de las prácticas; solo cambia el tipo (tipoCola). Se
  // instala antes de asignar direcciones para que no se ponga la cola por
  // defecto.
  // ------------------------------------------------------------------
  QueueSize t_control (QueueSizeUnit::PACKETS, tamCola);
  TrafficControlHelper h_tc;
  h_tc.SetRootQueueDisc (tipoCola, "MaxSize", QueueSizeValue (t_control));
  QueueDiscContainer c_colas = h_tc.Install (d_routerLan);

  // ------------------------------------------------------------------
  // Direccionamiento IP
  // ------------------------------------------------------------------
  Ipv4AddressHelper h_dir;

  // LAN comunitaria (una sola subred): personas + interfaz interna del router
  NetDeviceContainer c_dispLan (c_dispClientes);
  c_dispLan.Add (d_routerLan);
  h_dir.SetBase ("10.1.1.0", "255.255.255.0");
  Ipv4InterfaceContainer c_ifLan = h_dir.Assign (c_dispLan);

  h_dir.SetBase ("10.1.3.0", "255.255.255.252");
  Ipv4InterfaceContainer c_ifVoip = h_dir.Assign (c_enlaceVoip);
  h_dir.SetBase ("10.1.4.0", "255.255.255.252");
  h_dir.Assign (c_enlaceVideo);
  h_dir.SetBase ("10.1.5.0", "255.255.255.252");
  h_dir.Assign (c_enlaceTcp);

  Ipv4GlobalRoutingHelper::PopulateRoutingTables ();

  // Tablas ARP precargadas: ARP no es objeto de estudio y sus mensajes
  // podrían perderse en las colas saturadas al inicio de la simulación.
  NeighborCacheHelper h_arp;
  h_arp.PopulateNeighborCache ();

  Ipv4Address dirSrvVoip = c_ifVoip.GetAddress (1);

  // ------------------------------------------------------------------
  // Aplicaciones
  // ------------------------------------------------------------------
  // Las fuentes y sumideros UDP intercambian una cabecera SeqTsSize con el
  // instante de envío de cada paquete, para que el observador mida el retardo.
  // Los sumideros se paran 1 s después que las fuentes para que lleguen los
  // paquetes que aún estén en las colas al final de la medida.
  Time tFinSumideros = tSim + Seconds (1);

  // Arranque desfasado de cada persona: U(0,5) s
  Ptr<UniformRandomVariable> v_arranque = CreateObject<UniformRandomVariable> ();
  v_arranque->SetAttribute ("Min", DoubleValue (0.0));
  v_arranque->SetAttribute ("Max", DoubleValue (5.0));

  // Sumideros
  PacketSinkHelper h_sinkVoip ("ns3::UdpSocketFactory",
                               InetSocketAddress (Ipv4Address::GetAny (), PUERTO_VOIP));
  h_sinkVoip.SetAttribute ("EnableSeqTsSizeHeader", BooleanValue (true));
  PacketSinkHelper h_sinkVideo ("ns3::UdpSocketFactory",
                                InetSocketAddress (Ipv4Address::GetAny (), PUERTO_VIDEO));
  h_sinkVideo.SetAttribute ("EnableSeqTsSizeHeader", BooleanValue (true));
  PacketSinkHelper h_sinkTcp ("ns3::TcpSocketFactory",
                              InetSocketAddress (Ipv4Address::GetAny (), PUERTO_TCP));

  // Fuentes VoIP: una llamada en ambos sentidos, ON/OFF exponencial
  std::ostringstream on, off;
  on  << "ns3::ExponentialRandomVariable[Mean=" << tOnVoip  << "]";
  off << "ns3::ExponentialRandomVariable[Mean=" << tOffVoip << "]";
  OnOffHelper h_voipSubida ("ns3::UdpSocketFactory", InetSocketAddress (dirSrvVoip, PUERTO_VOIP));
  OnOffHelper h_voipBajada ("ns3::UdpSocketFactory", Address ());
  h_voipSubida.SetAttribute ("DataRate",   DataRateValue (DataRate (TASA_VOIP)));
  h_voipSubida.SetAttribute ("PacketSize", UintegerValue (TAM_VOIP));
  h_voipSubida.SetAttribute ("OnTime",     StringValue (on.str ()));
  h_voipSubida.SetAttribute ("OffTime",    StringValue (off.str ()));
  h_voipSubida.SetAttribute ("EnableSeqTsSizeHeader", BooleanValue (true));
  h_voipSubida.SetAttribute ("Tos",        UintegerValue (TOS_TIEMPO_REAL));

  h_voipBajada.SetAttribute ("DataRate",   DataRateValue (DataRate (TASA_VOIP)));
  h_voipBajada.SetAttribute ("PacketSize", UintegerValue (TAM_VOIP));
  h_voipBajada.SetAttribute ("OnTime",     StringValue (on.str ()));
  h_voipBajada.SetAttribute ("OffTime",    StringValue (off.str ()));
  h_voipBajada.SetAttribute ("EnableSeqTsSizeHeader", BooleanValue (true));
  h_voipBajada.SetAttribute ("Tos",        UintegerValue (TOS_TIEMPO_REAL));

  // Fuentes de vídeo (descendente): CBR desde el servidor
  OnOffHelper h_video ("ns3::UdpSocketFactory", Address ());
  h_video.SetConstantRate (tasaVideo, TAM_VIDEO);
  h_video.SetAttribute ("EnableSeqTsSizeHeader", BooleanValue (true));
  h_video.SetAttribute ("Tos", UintegerValue (TOS_TIEMPO_REAL));

  // Descargas TCP masivas (servidor -> persona)
  BulkSendHelper h_descarga ("ns3::TcpSocketFactory", Address ());
  h_descarga.SetAttribute ("MaxBytes", UintegerValue (0));
  h_descarga.SetAttribute ("SendSize", UintegerValue (TAM_TCP));

  // Observadores: uno por clase de tráfico
  Observador obsVoipSubida (tCalent, tSim);
  Observador obsVoipBajada (tCalent, tSim);
  Observador obsVideo      (tCalent, tSim);
  Observador obsDescarga   (tCalent, tSim);

  ApplicationContainer c_sumideros;
  ApplicationContainer sinkSrvVoip = h_sinkVoip.Install (n_srvVoip);
  obsVoipSubida.VigilarSumidero (sinkSrvVoip.Get (0));
  c_sumideros.Add (sinkSrvVoip);

  uint32_t numLlamadas = 0, numVideos = 0, numDescargas = 0;
  for (uint32_t i = 0; i < numClientes; i++)
    {
      Ptr<Node>   n_persona   = c_clientes.Get (i);
      Ipv4Address dirPersona  = c_ifLan.GetAddress (i);
      uint32_t    persona     = i % personas;   // posición en la vivienda
      ApplicationContainer fuentes;

      if (persona == 0)                         // llamada VoIP
        {
          ApplicationContainer sink = h_sinkVoip.Install (n_persona);
          obsVoipBajada.VigilarSumidero (sink.Get (0));
          c_sumideros.Add (sink);

          ApplicationContainer subida = h_voipSubida.Install (n_persona);
          obsVoipSubida.VigilarFuente (subida.Get (0));
          h_voipBajada.SetAttribute ("Remote",
                                     AddressValue (InetSocketAddress (dirPersona, PUERTO_VOIP)));
          ApplicationContainer bajada = h_voipBajada.Install (n_srvVoip);
          obsVoipBajada.VigilarFuente (bajada.Get (0));
          fuentes.Add (subida);
          fuentes.Add (bajada);
          numLlamadas++;
        }
      else if (persona == 1 || persona == 3)    // vídeo
        {
          ApplicationContainer sink = h_sinkVideo.Install (n_persona);
          obsVideo.VigilarSumidero (sink.Get (0));
          c_sumideros.Add (sink);

          h_video.SetAttribute ("Remote",
                                AddressValue (InetSocketAddress (dirPersona, PUERTO_VIDEO)));
          ApplicationContainer video = h_video.Install (n_srvVideo);
          obsVideo.VigilarFuente (video.Get (0));
          fuentes.Add (video);
          numVideos++;
        }
      else                                      // descarga TCP
        {
          ApplicationContainer sink = h_sinkTcp.Install (n_persona);
          obsDescarga.VigilarSumideroTcp (sink.Get (0));
          c_sumideros.Add (sink);

          h_descarga.SetAttribute ("Remote",
                                   AddressValue (InetSocketAddress (dirPersona, PUERTO_TCP)));
          fuentes.Add (h_descarga.Install (n_srvTcp));
          numDescargas++;
        }

      fuentes.Start (Seconds (v_arranque->GetValue ()));
      fuentes.Stop (tSim);
    }
  c_sumideros.Start (Seconds (0.0));
  c_sumideros.Stop (tFinSumideros);

  NS_LOG_INFO ("Actividades: " << numLlamadas << " llamadas, " << numVideos
               << " vídeos, " << numDescargas << " descargas");

  // ------------------------------------------------------------------
  // Simulación
  // ------------------------------------------------------------------
  NS_LOG_INFO ("Arranca simulación");
  Simulator::Stop (tFinSumideros);
  Simulator::Run ();
  NS_LOG_INFO ("Fin simulación");

  // Resultados por clase de tráfico (ventana de medida [tCalent, tSim])
  NS_LOG_INFO ("Ventana de medida: [" << tCalent.GetSeconds () << " s, "
               << tSim.GetSeconds () << " s]");
  if (numLlamadas > 0)
    {
      NS_LOG_INFO ("VoIP  bajada | retardo medio " << obsVoipBajada.RetardoMedio () << " ms"
                   << " | P95 " << obsVoipBajada.Percentil95 () << " ms"
                   << " | jitter " << obsVoipBajada.JitterMedio () << " ms"
                   << " | pérdidas " << obsVoipBajada.Perdidas () << " %");
      NS_LOG_INFO ("VoIP  subida | retardo medio " << obsVoipSubida.RetardoMedio () << " ms"
                   << " | P95 " << obsVoipSubida.Percentil95 () << " ms"
                   << " | jitter " << obsVoipSubida.JitterMedio () << " ms"
                   << " | pérdidas " << obsVoipSubida.Perdidas () << " %");
    }
  if (numVideos > 0)
    {
      NS_LOG_INFO ("Vídeo bajada | retardo medio " << obsVideo.RetardoMedio () << " ms"
                   << " | P95 " << obsVideo.Percentil95 () << " ms"
                   << " | jitter " << obsVideo.JitterMedio () << " ms"
                   << " | pérdidas " << obsVideo.Perdidas () << " %");
    }
  if (numDescargas > 0)
    {
      NS_LOG_INFO ("Descargas TCP | goodput agregado " << obsDescarga.Goodput () << " Mbps"
                   << " | por descarga " << obsDescarga.Goodput () / numDescargas << " Mbps");
    }

  NS_LOG_INFO ("Cola del router hacia el conmutador (tráfico descendente): "
               << c_colas.Get (0)->GetStats ().nTotalDroppedPackets
               << " paquetes descartados");
  NS_LOG_INFO ("Cola del conmutador hacia el router (tráfico ascendente): "
               << DynamicCast<SimpleNetDevice> (d_conmUplink)->GetQueue ()->GetTotalDroppedPackets ()
               << " paquetes descartados");

  Simulator::Destroy ();
  return 0;
}
