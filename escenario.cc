//
// Escenario de simulación del proyecto PSR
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
// Planificación y simulación de redes. Curso 2026-2027
//

#include "ns3/core-module.h"
#include "ns3/network-module.h"
#include "ns3/internet-module.h"
#include "ns3/point-to-point-module.h"
#include "ns3/applications-module.h"
#include "ns3/traffic-control-module.h"
#include "ns3/stats-module.h"

#include "escenario.h"
#include "conmutador.h"
#include "observador.h"
#include "validador.h"

#include <algorithm>
#include <cmath>

using namespace ns3;

NS_LOG_COMPONENT_DEFINE ("Escenario");

static MetricasUdp
Metricas (Observador &obs)
{
  MetricasUdp m;
  m.retardoMedio = obs.RetardoMedio ();
  m.retardo95    = obs.Retardo95 ();
  m.jitterMedio  = obs.JitterMedio ();
  m.perdidas     = obs.Perdidas ();
  return m;
}

Resultado
Escenario (const Parametros &par, Validador *validador)
{
  Resultado res;

  uint32_t personas = std::max (1u, std::min (par.personas, PERSONAS_MAX));
  const uint32_t numClientes = NUM_VIVIENDAS * personas;

  // Búfer en paquetes equivalente a buferMs de cola servida a C_SR
  uint32_t tamCola = std::max (1.0, std::round (par.buferMs / 1000.0
                                                * par.capacidadSR.GetBitRate ()
                                                / (TAM_TRAMA * 8)));
  res.tamCola = tamCola;

  NS_LOG_INFO ("C_SR = " << par.capacidadSR << ", cola = " << par.tipoCola
               << " (" << par.buferMs << " ms = " << tamCola << " p), "
               << personas << " personas/vivienda (" << numClientes << " usuarios)"
               << ", Tsim = " << par.tSim.GetSeconds () << " s");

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
  Ptr<NetDevice> d_routerLan    = n_conm->Add (n_routerCom, par.capacidadSR).Get (0);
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
  h_tc.SetRootQueueDisc (par.tipoCola, "MaxSize", QueueSizeValue (t_control));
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

  // Trazas PCAP (opcional, --pcap=true). SimpleNetDevice no genera trazas
  // PCAP, así que se capturan a nivel IP en las personas de la primera
  // vivienda: una por actividad (0 = VoIP, 1 = vídeo, 2 = descarga TCP).
  // Se abren con Wireshark o tcpdump. Ficheros: fase3grupo01-n<nodo>-i1.pcap
  if (par.pcap)
    {
      for (uint32_t i = 0; i < std::min (personas, 3u); i++)
        {
          h_pila.EnablePcapIpv4 ("fase3grupo01", c_clientes.Get (i)->GetObject<Ipv4> (), 1);
        }
    }

  // ------------------------------------------------------------------
  // Aplicaciones
  // ------------------------------------------------------------------
  // Las fuentes y sumideros UDP intercambian una cabecera SeqTsSize con el
  // instante de envío de cada paquete, para que el observador mida el retardo.
  // Los sumideros se paran 1 s después que las fuentes para que lleguen los
  // paquetes que aún estén en las colas al final de la medida.
  Time tFinSumideros = par.tSim + Seconds (1);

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
  on  << "ns3::ExponentialRandomVariable[Mean=" << par.tOnVoip  << "]";
  off << "ns3::ExponentialRandomVariable[Mean=" << par.tOffVoip << "]";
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
  h_video.SetConstantRate (par.tasaVideo, TAM_VIDEO);
  h_video.SetAttribute ("EnableSeqTsSizeHeader", BooleanValue (true));
  h_video.SetAttribute ("Tos", UintegerValue (TOS_TIEMPO_REAL));

  // Descargas TCP masivas (servidor -> persona)
  BulkSendHelper h_descarga ("ns3::TcpSocketFactory", Address ());
  h_descarga.SetAttribute ("MaxBytes", UintegerValue (0));
  h_descarga.SetAttribute ("SendSize", UintegerValue (TAM_TCP));

  // Observadores: uno por clase de tráfico
  Observador obsVoipSubida (par.tCalent, par.tSim);
  Observador obsVoipBajada (par.tCalent, par.tSim);
  Observador obsVideo      (par.tCalent, par.tSim);
  Observador obsDescarga   (par.tCalent, par.tSim);

  ApplicationContainer c_sumideros;
  ApplicationContainer sinkSrvVoip = h_sinkVoip.Install (n_srvVoip);
  obsVoipSubida.VigilarSumidero (sinkSrvVoip.Get (0));
  c_sumideros.Add (sinkSrvVoip);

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
          res.llamadas++;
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
          res.videos++;
        }
      else                                      // descarga TCP
        {
          ApplicationContainer sink = h_sinkTcp.Install (n_persona);
          obsDescarga.VigilarSumideroTcp (sink.Get (0));
          c_sumideros.Add (sink);

          h_descarga.SetAttribute ("Remote",
                                   AddressValue (InetSocketAddress (dirPersona, PUERTO_TCP)));
          fuentes.Add (h_descarga.Install (n_srvTcp));
          res.descargas++;
        }

      fuentes.Start (Seconds (v_arranque->GetValue ()));
      fuentes.Stop (par.tSim);
    }
  c_sumideros.Start (Seconds (0.0));
  c_sumideros.Stop (tFinSumideros);

  NS_LOG_INFO ("Actividades: " << res.llamadas << " llamadas, " << res.videos
               << " vídeos, " << res.descargas << " descargas");

  // Solo en modo validación: trazas de comprobación adicionales
  if (validador != nullptr)
    {
      validador->PrepararTrazas (par, n_conm, c_colas.Get (0));
    }

  // ------------------------------------------------------------------
  // Simulación
  // ------------------------------------------------------------------
  NS_LOG_INFO ("Arranca simulación");
  Simulator::Stop (tFinSumideros);
  Simulator::Run ();
  NS_LOG_INFO ("Fin simulación");

  // Resultados por clase de tráfico (ventana de medida [tCalent, tSim])
  res.vozBajada = Metricas (obsVoipBajada);
  res.vozSubida = Metricas (obsVoipSubida);
  res.video     = Metricas (obsVideo);
  res.goodput   = obsDescarga.Goodput ();
  res.descartesRouter = c_colas.Get (0)->GetStats ().nTotalDroppedPackets;
  res.descartesConmutador =
    DynamicCast<SimpleNetDevice> (d_conmUplink)->GetQueue ()->GetTotalDroppedPackets ();

  Simulator::Destroy ();
  return res;
}
