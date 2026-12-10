//
// Clase Validador: pruebas de verificación y validación. Implementación.
//
// Planificación y simulación de redes. Curso 2026-2027
//

#include "ns3/core-module.h"
#include "ns3/network-module.h"
#include "ns3/internet-module.h"
#include "ns3/applications-module.h"
#include "ns3/traffic-control-module.h"
#include "ns3/point-to-point-module.h"

#include "validador.h"
#include "punto.h"

#include <cmath>
#include <iomanip>
#include <sstream>

using namespace ns3;

NS_LOG_COMPONENT_DEFINE ("Validador");

// Precisión del intervalo de confianza (95 %) para la tabla de punto.h
#define PRECISION_IC 0.05
// Duración de cada tramo para estudiar el transitorio
#define TRAMO 5.0
// Umbrales de la Tabla de criterios de la memoria
#define UMBRAL_RETARDO_VOZ   100.0    // ms (Y.1541 clase 0)
#define UMBRAL_RETARDO_VIDEO 1000.0   // ms (Y.1541 clase 4)
#define UMBRAL_PERDIDAS      0.1      // % (1e-3)
#define UMBRAL_JITTER_VOZ    50.0     // ms (Y.1541 clase 0)

static std::string
Num (double valor, int decimales = 2)
{
  std::ostringstream s;
  s << std::fixed << std::setprecision (decimales) << valor;
  return s.str ();
}

// Tamaño a nivel IP: voz 200 octetos, vídeo 1428; datos TCP 1500; ACK ~40-60
static bool
EsUdp (uint32_t tam)
{
  return (tam >= 180 && tam < 400) || (tam >= 1420 && tam < 1470);
}

Validador::Validador (Parametros referencia, uint32_t muestras,
                      std::string disciplina, bool soloValidacion)
{
  m_referencia     = referencia;
  m_muestras       = std::max (1u, muestras);
  m_disciplina     = disciplina;
  m_soloValidacion = soloValidacion;
  m_fallos         = 0;
}

void
Validador::Comprueba (std::string prueba, std::string esperado,
                      std::string obtenido, bool superada)
{
  NS_LOG_INFO ((superada ? "[ OK ] " : "[FALLO] ") << prueba
               << " | esperado: " << esperado << " | obtenido: " << obtenido);
  if (!superada)
    {
      m_fallos++;
    }
}

uint32_t
Validador::Ejecutar ()
{
  if (!m_soloValidacion)
    {
      NS_LOG_INFO ("===== VERIFICACIÓN =====");
      PruebaFuenteVoz ();
      PruebaSinCongestion ();
      PruebaFullDuplex ();
    }
  NS_LOG_INFO ("===== VALIDACIÓN =====");
  Validacion ();
  NS_LOG_INFO ("===== FIN: " << m_fallos << " pruebas no superadas =====");
  return m_fallos;
}

// ----------------------------------------------------------------------
// Trazas de comprobación
// ----------------------------------------------------------------------
void
Validador::PrepararTrazas (const Parametros &par, Ptr<Conmutador> conmutador,
                           Ptr<QueueDisc> colaRouter)
{
  m_inicio = par.tCalent;
  m_fin    = par.tSim;
  m_envioVoz.clear ();
  m_enviadosUdp = m_recibidosUdp = m_descartesUdp = m_descartesTcp = 0;
  m_paquetesVideo = m_paquetesVozBaj = 0;
  m_permanencia.Reset ();
  m_retardoTramo.clear ();
  m_octetosTramo.clear ();

  // Conmutador: no debe tener pila IP
  m_conmutadorConIp  = conmutador->GetObject<Ipv4> () != nullptr;
  m_dispositivosConm = conmutador->GetNDevices ();
  std::ostringstream tam;
  tam << colaRouter->GetMaxSize ();
  m_tamColaRouter = tam.str ();

  // Fuentes y sumideros
  Config::Connect ("/NodeList/*/ApplicationList/*/$ns3::OnOffApplication/Tx",
                   MakeCallback (&Validador::PaqueteEnviado, this));
  Config::ConnectWithoutContext ("/NodeList/*/ApplicationList/*/$ns3::PacketSink/RxWithSeqTsSize",
                                 MakeCallback (&Validador::PaqueteRecibido, this));
  Config::ConnectWithoutContext ("/NodeList/*/ApplicationList/*/$ns3::PacketSink/Rx",
                                 MakeCallback (&Validador::OctetosTcp, this));
  // Tiempo de permanencia en la cola del router
  colaRouter->TraceConnectWithoutContext ("SojournTime",
                                          MakeCallback (&Validador::Permanencia, this));
  // Descartes en todas las colas de todos los nodos
  for (uint32_t n = 0; n < NodeList::GetNNodes (); n++)
    {
      Ptr<Node> nodo = NodeList::GetNode (n);
      Ptr<TrafficControlLayer> tc = nodo->GetObject<TrafficControlLayer> ();
      for (uint32_t k = 0; k < nodo->GetNDevices (); k++)
        {
          Ptr<NetDevice> disp = nodo->GetDevice (k);
          Ptr<Queue<Packet>> cola;
          if (Ptr<SimpleNetDevice> s = DynamicCast<SimpleNetDevice> (disp))
            {
              cola = s->GetQueue ();
            }
          if (Ptr<PointToPointNetDevice> p = DynamicCast<PointToPointNetDevice> (disp))
            {
              cola = p->GetQueue ();
            }
          if (cola)
            {
              cola->TraceConnectWithoutContext ("Drop",
                MakeCallback (&Validador::DescarteDispositivo, this));
            }
          if (tc)
            {
              Ptr<QueueDisc> qd = tc->GetRootQueueDiscOnDevice (disp);
              if (qd)
                {
                  qd->TraceConnectWithoutContext ("DropBeforeEnqueue",
                    MakeCallback (&Validador::DescarteCola, this));
                  qd->TraceConnectWithoutContext ("DropAfterDequeue",
                    MakeCallback (&Validador::DescarteCola, this));
                }
            }
        }
    }
}

void
Validador::PaqueteEnviado (std::string contexto, Ptr<const Packet> paquete)
{
  m_enviadosUdp++;
  if (paquete->GetSize () == TAM_VOIP)
    {
      m_envioVoz[contexto].push_back (Simulator::Now ().GetSeconds ());
    }
}

void
Validador::PaqueteRecibido (Ptr<const Packet> /*paquete*/, const Address &/*origen*/,
                            const Address &destino, const SeqTsSizeHeader &cabecera)
{
  m_recibidosUdp++;
  Time ahora = Simulator::Now ();
  uint16_t puerto = InetSocketAddress::ConvertFrom (destino).GetPort ();
  Ipv4Address dir = InetSocketAddress::ConvertFrom (destino).GetIpv4 ();
  bool haciaVecino = Ipv4Mask ("255.255.255.0").IsMatch (dir, Ipv4Address ("10.1.1.0"));
  bool enVentana = ahora >= m_inicio && ahora <= m_fin;

  if (puerto == PUERTO_VOIP && haciaVecino)
    {
      double retardo = (ahora - cabecera.GetTs ()).GetSeconds () * 1000.0;
      m_retardoTramo[(int) (ahora.GetSeconds () / TRAMO)].Update (retardo);
      if (enVentana)
        {
          m_paquetesVozBaj++;
        }
    }
  if (puerto == PUERTO_VIDEO && enVentana)
    {
      m_paquetesVideo++;
    }
}

void
Validador::OctetosTcp (Ptr<const Packet> paquete, const Address &origen)
{
  if (InetSocketAddress::IsMatchingType (origen))
    {
      Ipv4Address dir = InetSocketAddress::ConvertFrom (origen).GetIpv4 ();
      if (Ipv4Mask ("255.255.255.252").IsMatch (dir, Ipv4Address ("10.1.5.0")))
        {
          m_octetosTramo[(int) (Simulator::Now ().GetSeconds () / TRAMO)] += paquete->GetSize ();
        }
    }
}

void
Validador::DescarteDispositivo (Ptr<const Packet> paquete)
{
  EsUdp (paquete->GetSize ()) ? m_descartesUdp++ : m_descartesTcp++;
}

void
Validador::DescarteCola (Ptr<const QueueDiscItem> item, const char */*motivo*/)
{
  EsUdp (item->GetSize ()) ? m_descartesUdp++ : m_descartesTcp++;
}

void
Validador::Permanencia (Time tiempo)
{
  if (Simulator::Now () >= m_inicio && Simulator::Now () <= m_fin)
    {
      m_permanencia.Update (tiempo.GetSeconds () * 1000.0);
    }
}

// ----------------------------------------------------------------------
// Verificación
// ----------------------------------------------------------------------

// V1. Fuente de voz: un paquete cada 20 ms durante el habla, periodos de
// habla y silencio exponenciales de media 1,0 y 1,35 s, actividad 42,5 %
void
Validador::PruebaFuenteVoz ()
{
  Parametros par = m_referencia;
  par.personas = 1;              // solo llamadas: 10 en cada sentido
  par.tSim     = Seconds (600);
  NS_LOG_INFO ("-- V1. Fuente de voz (P = 1, 600 s, 20 fuentes)");
  Escenario (par, this);

  uint64_t paquetes = 0, intervalos = 0, de20ms = 0, nHabla = 0, nSilencio = 0;
  double habla = 0, silencio = 0, activo = 0;
  for (auto &fuente : m_envioVoz)
    {
      std::vector<double> &t = fuente.second;
      paquetes += t.size ();
      if (t.size () < 2)
        {
          continue;
        }
      activo += t.back () - t.front ();
      double inicioHabla = t[0];
      for (size_t i = 1; i < t.size (); i++)
        {
          double dt = t[i] - t[i - 1];
          if (dt < 0.0205)       // dentro de un periodo de habla
            {
              intervalos++;
              if (std::abs (dt - 0.020) < 1e-5)
                {
                  de20ms++;
                }
            }
          else                   // termina un periodo de habla
            {
              habla += t[i - 1] - inicioHabla + 0.020;
              nHabla++;
              silencio += dt - 0.020;
              nSilencio++;
              inicioHabla = t[i];
            }
        }
    }
  double mediaHabla    = nHabla ? habla / nHabla : 0;
  double mediaSilencio = nSilencio ? silencio / nSilencio : 0;
  double actividad     = activo > 0 ? 100.0 * paquetes * 0.020 / activo : 0;

  Comprueba ("V1 intervalo entre paquetes de voz", "20 ms en todos",
             std::to_string (de20ms) + " de " + std::to_string (intervalos),
             intervalos > 0 && de20ms == intervalos);
  // Los periodos de habla se completan hasta el último paquete de 20 ms:
  // se admite una desviación del 10 %
  Comprueba ("V1 duración media del habla", "1,0 s (+/- 10 %)",
             Num (mediaHabla, 3) + " s", std::abs (mediaHabla - 1.0) < 0.10);
  Comprueba ("V1 duración media del silencio", "1,35 s (+/- 10 %)",
             Num (mediaSilencio, 3) + " s", std::abs (mediaSilencio - 1.35) < 0.135);
  Comprueba ("V1 actividad de la voz", "42,5 % (+/- 2 puntos)",
             Num (actividad, 1) + " %", std::abs (actividad - 42.5) < 2.0);
}

// V2 y V3. Sin descargas no hay congestión: el retardo es el de los enlaces
// y el vídeo llega a su tasa nominal, sin pérdidas
void
Validador::PruebaSinCongestion ()
{
  Parametros par = m_referencia;
  par.personas = 2;              // voz y vídeo, sin descargas
  NS_LOG_INFO ("-- V2/V3. Sin congestión (P = 2, sin descargas)");
  Resultado res = Escenario (par, this);

  double ventana = (par.tSim - par.tCalent).GetSeconds ();
  double paqPorSegundo = m_paquetesVideo / (res.videos * ventana);
  double esperadoVideo = par.tasaVideo.GetBitRate () / (TAM_VIDEO * 8.0);
  Comprueba ("V2 paquetes de vídeo por flujo", Num (esperadoVideo, 1) + " paquetes/s (+/- 0,5 %)",
             Num (paqPorSegundo, 1) + " paquetes/s",
             std::abs (paqPorSegundo - esperadoVideo) < 0.005 * esperadoVideo);

  // Retardo: 30 ms + transmisión en los dos enlaces de 1 Gbps y en el de
  // 100 Gbps + propagación de los dos cables de 1 us
  double acceso = DataRate (TASA_ACCESO).GetBitRate ();
  double inet   = DataRate (TASA_INTERNET).GetBitRate ();
  double vozIp = 200 * 8, videoIp = 1428 * 8;
  double esperadoVoz   = 30 + 1000 * (2 * vozIp / acceso + vozIp / inet + 2e-6);
  double esperadoVideoRet = 30 + 1000 * (2 * videoIp / acceso + videoIp / inet + 2e-6);
  Comprueba ("V3 retardo de la voz sin congestión", Num (esperadoVoz, 4) + " ms (+0,01 ms en bajada)",
             Num (res.vozSubida.retardoMedio, 4) + " ms (subida), "
             + Num (res.vozBajada.retardoMedio, 4) + " ms (bajada)",
             std::abs (res.vozSubida.retardoMedio - esperadoVoz) < 0.001
             && res.vozBajada.retardoMedio >= esperadoVoz - 0.001
             && res.vozBajada.retardoMedio - esperadoVoz < 0.01);
  // En la bajada, los paquetes que coinciden en el router esperan a que se
  // transmita el anterior: se admite hasta 0,01 ms por encima
  Comprueba ("V3 retardo del vídeo sin congestión", Num (esperadoVideoRet, 4) + " ms (+0,01 ms)",
             Num (res.video.retardoMedio, 4) + " ms",
             res.video.retardoMedio >= esperadoVideoRet - 0.001
             && res.video.retardoMedio - esperadoVideoRet < 0.01);
  Comprueba ("V3 pérdidas sin congestión", "0 %",
             Num (res.vozBajada.perdidas + res.vozSubida.perdidas + res.video.perdidas, 3) + " %",
             res.vozBajada.perdidas == 0 && res.vozSubida.perdidas == 0 && res.video.perdidas == 0);
}

// V7. Enlaces full-dúplex: dos equipos conectados al conmutador transmiten
// a la vez, uno hacia el otro, 900 Mb/s cada uno
static uint64_t g_recibidoDuplex[2];
static void RecibeDuplex0 (Ptr<const Packet> p, const Address &/*a*/)
{
  if (Simulator::Now () >= Seconds (1)) g_recibidoDuplex[0] += p->GetSize ();
}
static void RecibeDuplex1 (Ptr<const Packet> p, const Address &/*a*/)
{
  if (Simulator::Now () >= Seconds (1)) g_recibidoDuplex[1] += p->GetSize ();
}

void
Validador::PruebaFullDuplex ()
{
  NS_LOG_INFO ("-- V7. Enlace full-dúplex (2 equipos, 900 Mb/s en cada sentido)");
  g_recibidoDuplex[0] = g_recibidoDuplex[1] = 0;
  NodeContainer equipos (2);
  Ptr<Conmutador> conm = CreateObject<Conmutador> ();
  NetDeviceContainer disp = conm->Add (equipos, DataRate (TASA_ACCESO));
  InternetStackHelper pila;
  pila.SetIpv6StackInstall (false);
  pila.Install (equipos);
  Ipv4AddressHelper dir ("10.9.0.0", "255.255.255.0");
  Ipv4InterfaceContainer ifs = dir.Assign (disp);
  NeighborCacheHelper arp;
  arp.PopulateNeighborCache ();
  for (uint32_t i = 0; i < 2; i++)
    {
      PacketSinkHelper sumidero ("ns3::UdpSocketFactory",
                                 InetSocketAddress (Ipv4Address::GetAny (), 9));
      ApplicationContainer s = sumidero.Install (equipos.Get (i));
      s.Get (0)->TraceConnectWithoutContext ("Rx",
        MakeCallback (i == 0 ? &RecibeDuplex0 : &RecibeDuplex1));
      OnOffHelper fuente ("ns3::UdpSocketFactory",
                          InetSocketAddress (ifs.GetAddress (1 - i), 9));
      fuente.SetConstantRate (DataRate ("900Mbps"), TAM_VIDEO);
      ApplicationContainer f = fuente.Install (equipos.Get (i));
      f.Start (Seconds (0.1));
      f.Stop (Seconds (3));
    }
  Simulator::Stop (Seconds (3.1));
  Simulator::Run ();
  Simulator::Destroy ();
  double ab = g_recibidoDuplex[1] * 8 / 2e6, ba = g_recibidoDuplex[0] * 8 / 2e6;
  Comprueba ("V7 enlace full-dúplex", "900 Mb/s en cada sentido (+/- 1 %)",
             Num (ab, 1) + " y " + Num (ba, 1) + " Mb/s",
             std::abs (ab - 900) < 9 && std::abs (ba - 900) < 9);
}

// V4, V5, V6 y V8: sobre el escenario de referencia con FIFO
void
Validador::PruebasReferencia (const Resultado &res)
{
  Parametros &par = m_referencia;
  NS_LOG_INFO ("-- V4/V5/V6/V8. Escenario de referencia con FIFO");
  std::string tamEsperado = std::to_string (res.tamCola) + "p";
  Comprueba ("V4 tamaño de la cola del router",
             Num (par.buferMs, 0) + " ms a " + Num (par.capacidadSR.GetBitRate () / 1e9, 1)
             + " Gb/s = " + tamEsperado, m_tamColaRouter, m_tamColaRouter == tamEsperado);
  Comprueba ("V4 permanencia máxima en la cola del router",
             "<= " + Num (par.buferMs, 0) + " ms", Num (m_permanencia.Max (), 2) + " ms",
             m_permanencia.Max () <= par.buferMs + 0.1);
  Comprueba ("V5 conservación de paquetes UDP", "enviados = recibidos + descartados",
             std::to_string (m_enviadosUdp) + " = " + std::to_string (m_recibidosUdp)
             + " + " + std::to_string (m_descartesUdp),
             m_enviadosUdp == m_recibidosUdp + m_descartesUdp);
  uint32_t dispEsperados = 2 + NUM_VIVIENDAS * par.personas;  // puente + usuarios + router
  Comprueba ("V6 conmutador de nivel 2",
             "sin pila IP, " + std::to_string (dispEsperados) + " dispositivos",
             std::string (m_conmutadorConIp ? "con" : "sin") + " pila IP, "
             + std::to_string (m_dispositivosConm) + " dispositivos",
             !m_conmutadorConIp && m_dispositivosConm == dispEsperados);
  // V8. TCP ocupa toda la capacidad que dejan libre la voz y el vídeo
  double ventana = (par.tSim - par.tCalent).GetSeconds ();
  double videoIp = m_paquetesVideo * 1428 * 8 / ventana / 1e6;
  double vozIp   = m_paquetesVozBaj * 200 * 8 / ventana / 1e6;
  double esperado = (par.capacidadSR.GetBitRate () / 1e6 - videoIp - vozIp)
                    * TAM_TCP / TAM_TRAMA;
  Comprueba ("V8 uso de la capacidad por TCP",
             "(" + Num (par.capacidadSR.GetBitRate () / 1e6, 0) + " - " + Num (videoIp, 1)
             + " - " + Num (vozIp, 1) + ") x 1460/1500 = " + Num (esperado, 1)
             + " Mb/s (+/- 0,5 %)", Num (res.goodput, 1) + " Mb/s",
             std::abs (res.goodput - esperado) < 0.005 * esperado);
}

// ----------------------------------------------------------------------
// Validación: escenario de referencia con las tres disciplinas
// ----------------------------------------------------------------------
void
Validador::Validacion ()
{
  std::vector<std::string> disciplinas;
  if (m_disciplina == "todas")
    {
      disciplinas = {"ns3::FifoQueueDisc", "ns3::PfifoFastQueueDisc", "ns3::FqCoDelQueueDisc"};
    }
  else
    {
      disciplinas = {m_disciplina};
    }

  std::map<int, Punto> retardoTramo, goodputTramo;   // transitorio (FIFO)

  for (const std::string &cola : disciplinas)
    {
      Parametros par = m_referencia;
      par.tipoCola = cola;
      Punto d95Voz, perdVoz, jitVoz, d95VozSub, perdVozSub, jitVozSub, d95Video, perdVideo;
      Punto goodput;
      Punto permMedia, permMax;

      for (uint32_t m = 0; m < m_muestras; m++)
        {
          NS_LOG_INFO ("-- Validación: " << cola << ", muestra " << m + 1 << " de " << m_muestras);
          Resultado res = Escenario (par, this);
          d95Voz.Update (res.vozBajada.retardo95);
          perdVoz.Update (res.vozBajada.perdidas);
          jitVoz.Update (res.vozBajada.jitterMedio);
          jitVozSub.Update (res.vozSubida.jitterMedio);
          d95VozSub.Update (res.vozSubida.retardo95);
          perdVozSub.Update (res.vozSubida.perdidas);
          d95Video.Update (res.video.retardo95);
          perdVideo.Update (res.video.perdidas);
          goodput.Update (res.goodput);
          permMedia.Update (m_permanencia.Avg ());
          permMax.Update (m_permanencia.Max ());

          if (cola == "ns3::FifoQueueDisc")
            {
              // La primera muestra con FIFO sirve también para la verificación
              if (m == 0 && !m_soloValidacion)
                {
                  PruebasReferencia (res);
                }
              for (auto &t : m_retardoTramo)
                {
                  retardoTramo[t.first].Update (t.second.Avg ());
                }
              for (auto &t : m_octetosTramo)
                {
                  goodputTramo[t.first].Update (t.second * 8 / TRAMO / 1e6);
                }
            }
        }

      // Media de las muestras y, si hay más de una, intervalo de confianza
      // al 95 % con la t de Student (clase Punto de la asignatura)
      auto Valor = [this] (Punto &p, int dec) {
        std::string s = Num (p.Valor (), dec);
        if (m_muestras > 1)
          {
            s += " +/- " + Num (p.IC (PRECISION_IC), dec + 1);
          }
        return s;
      };
      NS_LOG_INFO ("   " << cola << " (" << m_muestras << " muestras):");
      NS_LOG_INFO ("     retardo máx. 95 % voz bajada: " << Valor (d95Voz, 2) << " ms");
      NS_LOG_INFO ("     pérdidas voz bajada:         " << Valor (perdVoz, 4) << " %");
      NS_LOG_INFO ("     jitter medio voz bajada:     " << Valor (jitVoz, 3) << " ms");
      NS_LOG_INFO ("     retardo máx. 95 % voz subida: " << Valor (d95VozSub, 2) << " ms");
      NS_LOG_INFO ("     pérdidas voz subida:         " << Valor (perdVozSub, 4) << " %");
      NS_LOG_INFO ("     retardo máx. 95 % vídeo:      " << Valor (d95Video, 2) << " ms");
      NS_LOG_INFO ("     pérdidas vídeo:              " << Valor (perdVideo, 4) << " %");
      NS_LOG_INFO ("     goodput agregado:            " << Valor (goodput, 1) << " Mb/s");
      NS_LOG_INFO ("     permanencia cola router:     media " << Valor (permMedia, 2)
                   << " ms, máxima " << Valor (permMax, 2) << " ms");

      // Criterios de la memoria, sobre la media de las muestras
      bool cumple = d95Voz.Valor () <= UMBRAL_RETARDO_VOZ
                    && perdVoz.Valor () <= UMBRAL_PERDIDAS
                    && jitVoz.Valor () <= UMBRAL_JITTER_VOZ
                    && jitVozSub.Valor () <= UMBRAL_JITTER_VOZ
                    && d95VozSub.Valor () <= UMBRAL_RETARDO_VOZ
                    && perdVozSub.Valor () <= UMBRAL_PERDIDAS
                    && d95Video.Valor () <= UMBRAL_RETARDO_VIDEO
                    && perdVideo.Valor () <= UMBRAL_PERDIDAS
                    && goodput.Valor () > 0;
      NS_LOG_INFO ("     cumple los criterios:        " << (cumple ? "sí" : "no"));

      // Comportamiento esperado de cada disciplina en la hora punta
      if (cola == "ns3::FifoQueueDisc")
        {
          Comprueba ("Validación FIFO: reproduce el problema",
                     "no cumple (retardo de la voz > 100 ms) y goodput > 0",
                     Num (d95Voz.Valor (), 1) + " ms, " + Num (goodput.Valor (), 1) + " Mb/s",
                     !cumple && d95Voz.Valor () > UMBRAL_RETARDO_VOZ
                     && goodput.Valor () > 0);
        }
      else if (cola == "ns3::PfifoFastQueueDisc")
        {
          Comprueba ("Validación pfifo_fast: prioriza la voz",
                     "cumple (retardo de la voz cerca de 30 ms)",
                     Num (d95Voz.Valor (), 2) + " ms", cumple);
        }
      else if (cola == "ns3::FqCoDelQueueDisc")
        {
          Comprueba ("Validación FQ-CoDel: controla la cola",
                     "cumple y permanencia media en cola < 5 ms (Target)",
                     Num (permMedia.Valor (), 2) + " ms", cumple
                     && permMedia.Valor () < 5.0);
        }
    }

  if (!retardoTramo.empty ())
    {
      NS_LOG_INFO ("   Transitorio (FIFO, media de " << m_muestras << " muestras):");
      NS_LOG_INFO ("     tramo (s)   retardo voz bajada (ms)   goodput (Mb/s)");
      for (auto &t : retardoTramo)
        {
          double ini = t.first * TRAMO;
          if (ini >= m_referencia.tSim.GetSeconds ())
            {
              continue;
            }
          NS_LOG_INFO ("     " << std::setw (3) << ini << " - " << std::setw (3) << ini + TRAMO
                       << "   " << std::setw (12) << Num (t.second.Valor (), 1)
                       << "   " << std::setw (16) << Num (goodputTramo[t.first].Valor (), 1));
        }
    }
}
