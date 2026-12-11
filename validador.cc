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
/* <cmath> para std::abs (valor absoluto en las tolerancias)
 <iomanip> para formatear decimales (std::fixed, std::setprecision, std::setw)
 <sstream> para construir cadenas de texto (std::ostringstream).*/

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

//FORMATEAR DOUBLE A 2 DECIMALES (Limpieza)
static std::string
Num (double valor, int decimales = 2)
{
  std::ostringstream s;
  s << std::fixed << std::setprecision (decimales) << valor;
  return s.str ();
}

//EsUdp -> Comprueba si el mensaje va sobre UDP
// Tamaño a nivel IP: voz 200 octetos, vídeo 1428; datos TCP 1500; ACK ~40-60

static bool
EsUdp (uint32_t tam)
{
  return (tam >= 180 && tam < 400) || (tam >= 1420 && tam < 1470);
}


/* Validador::Validador
Guarda la configuración base del escenario (m_referencia), garantiza que al menos se tome 1 muestra,
guarda qué cola evaluar, si debe saltarse las pruebas unitarias (m_soloValidacion)
e inicializa a 0 el contador de errores (m_fallos).
*/

Validador::Validador (Parametros referencia, uint32_t muestras,
                      std::string disciplina, bool soloValidacion)
{
  m_referencia     = referencia;
  m_muestras       = std::max (1u, muestras); //minimo 1 muestra
  m_disciplina     = disciplina;
  m_soloValidacion = soloValidacion;
  m_fallos         = 0;
}

/* Validador::Comprueba
Centraliza la impresión y el conteo de todas las pruebas. Si superada es false, 
imprime [FALLO] e incrementa m_fallos.
*/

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

uint32_t totalNodos = NodeList::GetNNodes ();

/* Validador::Ejecutar
Lanza las pruebas de Verificación (V1, V2/V3, V7) salvo que se pida solo validar; 
después lanza la Validación (que a su vez llama a PruebasReferencia para V4/V5/V6/V8), y 
devuelve el número total de fallos al main
*/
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

// Validador::PrepararTrazas
//Pone todo a 0 antes de cada simulacion para no mezclar los datos de una ejecucion y otra.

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

  //TIENE CONTEXTO, necesitamos saber exactamente qué fuente envió cada paquete de voz
  Config::Connect ("/NodeList/*/ApplicationList/*/$ns3::OnOffApplication/Tx",
                   MakeCallback (&Validador::PaqueteEnviado, this));

  //Sumidero UDP con numero de secuencia y marca de tiempo para calcular el retardo
  Config::ConnectWithoutContext ("/NodeList/*/ApplicationList/*/$ns3::PacketSink/RxWithSeqTsSize",
                                 MakeCallback (&Validador::PaqueteRecibido, this));

  //Sumidero normal (para TCP)
  Config::ConnectWithoutContext ("/NodeList/*/ApplicationList/*/$ns3::PacketSink/Rx",
                                 MakeCallback (&Validador::OctetosTcp, this));

  // Tiempo de permanencia en la cola del router
  colaRouter->TraceConnectWithoutContext ("SojournTime",
                                          MakeCallback (&Validador::Permanencia, this));

  /* NodeList::GetNNodes () devuelve el número total de nodos que existen actualmente en
  toda la topología de la simulación.

  El bucle exterior recorre todos los nodos de la red uno por uno y el bucle interior
  (nodo->GetNDevices ()) recorre todas las tarjetas de red (NetDevice) instaladas en cada nodo 
  para conectarles las trazas de descarte de paquetes: */

  // Descartes en todas las colas de todos los nodos
  for (uint32_t indiceNodo = 0; indiceNodo < totalNodos; indiceNodo++)
    {
      Ptr<Node> nodoActual = NodeList::GetNode (indiceNodo);
      Ptr<TrafficControlLayer> tcl = nodoActual->GetObject<TrafficControlLayer> ();
      for (uint32_t indiceDisp = 0; indiceDisp < nodoActual->GetNDevices (); indiceDisp++)
        {
          Ptr<NetDevice> disp = nodoActual->GetDevice (indiceDisp);
          Ptr<Queue<Packet>> cola;
          // Comprobamos si el dispositivo es de red local (SimpleNetDevice) o punto a punto
          if (Ptr<SimpleNetDevice> dispLocal = DynamicCast<SimpleNetDevice> (disp))
            {
              cola = dispLocal->GetQueue ();
            }
          if (Ptr<PointToPointNetDevice> dispP2P = DynamicCast<PointToPointNetDevice> (disp))
            {
              cola = dispP2P->GetQueue ();
            }
            // Si el dispositivo tiene cola física, conectamos su traza de descarte
          if (cola)
            {
              cola->TraceConnectWithoutContext ("Drop",
                MakeCallback (&Validador::DescarteDispositivo, this));
            }
            // Si el nodo tiene capa de control de tráfico y una QueueDisc en este dispositivo
          if (tcl)
            {
              Ptr<QueueDisc> qd = tcl->GetRootQueueDiscOnDevice (disp);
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
//Validador::PaqueteEnviado

/* Incrementa el contador global de paquetes UDP generados. Si el paquete es de voz (TAM_VOIP)
guarda el instante actual (Simulator::Now()) en el vector asociado a esa 
fuente (m_envioVoz[contexto]) para analizar sus ráfagas en V1. */
void
Validador::PaqueteEnviado (std::string contexto, Ptr<const Packet> paquete)
{
  m_enviadosUdp++;
  if (paquete->GetSize () == TAM_VOIP)
    {
      m_envioVoz[contexto].push_back (Simulator::Now ().GetSeconds ());
    }
}

// Validador::PaqueteRecibido

/* Se ejecuta cada vez que llega un paquete UDP, extrae el puerto y la IP, si es 10.1.1.0 es
para los vecinos (trafico bajada).

Si es voz de bajada calcula el retardo restandole el timestamp  de emision (cabeceraTs) al
t actual (ahora) y lo clasifica en su tramo.

Si estamos dentro de la ventana estacionaria (enVentana), contabiliza los paquetes recibidos de voz
de bajada y vídeo para calcular luego las tasas en V2 y V8 */

void
Validador::PaqueteRecibido (Ptr<const Packet> /*paquete*/, const Address &/*origen*/,
                            const Address &destino, const SeqTsSizeHeader &cabecera)
{
  m_recibidosUdp++;
  Time ahora = Simulator::Now ();
  uint16_t puerto = InetSocketAddress::ConvertFrom (destino).GetPort ();
  Ipv4Address dir = InetSocketAddress::ConvertFrom (destino).GetIpv4 ();
  bool haciaVecino = Ipv4Mask ("255.255.255.0").IsMatch (dir, Ipv4Address ("10.1.1.0"));
  bool enVentana = ahora >= m_inicio && ahora <= m_fin; //dentro de ventana de medicion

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

/* Validador::OctetosTcp
// Filtra los paquetes recibidos en PacketSink cuya IP origen pertenece a 10.1.5.0/30
// (el servidor remoto de descargas TCP) y suma sus bytes en el tramo de 5 s actual para medir el
// goodput (rendimiento a nivel de aplicación) TCP a lo largo del tiempo.
*/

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

/* Validador::DescarteDisp/Cola
// Incrementan descartes UDP o TCP segun sea UDP o no.
*/
void
Validador::DescarteDispositivo (Ptr<const Packet> paquete)
{
  EsUdp (paquete->GetSize ()) ? m_descartesUdp++ : m_descartesTcp++;
}

// Mantenemos motivo para que no nos de fallo al compilar pero no lo utilizamos
void
Validador::DescarteCola (Ptr<const QueueDiscItem> item, const char */*motivo*/)
{
  EsUdp (item->GetSize ()) ? m_descartesUdp++ : m_descartesTcp++;
}

/* Validador::Permanencia
// registra el tiempo de espera en cola (SojournTime en ms) dentro de
// m_permanencia si estamos en régimen estacionario.
*/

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

/* Validador::PruebaFuenteVoz
// Verificación estadística del modelo de fuente de voz (VoIP): 
// Un paquete cada 20 ms durante el habla, periodos de
// habla y silencio exponenciales de media 1,0 y 1,35 s, actividad 42,5 %
*/

void
Validador::PruebaFuenteVoz ()
{
  // 1. CONFIGURACIÓN DEL ESCENARIO AISLADO PARA VOZ
  // Copiamos los parámetros base, pero dejamos solo 1 persona por vivienda (solo voz)
  // y alargamos la simulación a 600 s (10 min) para tener suficientes ciclos habla/silencio.

  Parametros par = m_referencia;
  par.personas = 1;               // 10 viviendas x 1 persona = 10 llamadas (20 fuentes: subida y bajada)
  par.tSim     = Seconds (600);   // 10 minutos para que converjan las medias exponenciales

  NS_LOG_INFO ("-- V1. Fuente de voz (P = 1, 600 s, 20 fuentes)");

  // Ejecutamos la simulación. Al arrancar, Escenario() llama a PrepararTrazas(),
  // que irá rellenando el mapa m_envioVoz con los instantes de envío de cada fuente.

  Escenario (par, this);

  // 2. CONSTANTES DEL MODELO TELEFÓNICO (BRADY)
  const double PERIODO_PAQUETE_VOZ = 0.020;   // Cada paquete transporta 20 ms (0,020 s) de audio
  const double UMBRAL_FIN_RAFAGA   = 0.0205;  // Si el siguiente paquete tarda > 20,5 ms, hubo silencio
  const double TOLERANCIA_20MS     = 1e-5;    // Margen por redondeo en coma flotante (0,01 ms)

  // 3. ACUMULADORES ESTADÍSTICOS GLOBALES (SUMANDO LAS 20 FUENTES)
  uint64_t totalPaquetesVoz           = 0;
  uint64_t totalIntervalosIntraRafaga = 0;
  uint64_t intervalosExactosDe20ms    = 0;
  uint64_t numPeriodosHabla           = 0;
  uint64_t numPeriodosSilencio        = 0;

  double sumaDuracionHabla            = 0.0;
  double sumaDuracionSilencio         = 0.0;
  double tiempoTotalObservado         = 0.0;

  // 4. ANÁLISIS DE LAS TRAZAS DE ENVÍO DE CADA FUENTE
  
  // m_envioVoz es un mapa: clave = ruta de la aplicación, valor = vector de tiempos (s)
  for (const auto &parFuente : m_envioVoz)
    {
      const std::vector<double> &instantesEnvio = parFuente.second;
      totalPaquetesVoz += instantesEnvio.size ();

      // Si una fuente envió menos de 2 paquetes, no podemos calcular intervalos entre ellos
      if (instantesEnvio.size () < 2)
        {
          continue;
        }

      // Tiempo total transcurrido desde el primer paquete hasta el último de esta fuente
      double primerPaquete = instantesEnvio.front ();
      double ultimoPaquete = instantesEnvio.back ();
      tiempoTotalObservado += (ultimoPaquete - primerPaquete);

      // El primer paquete enviado marca el inicio de la primera ráfaga de habla
      double inicioRafagaActual = instantesEnvio[0];

      // Recorremos los paquetes consecutivos para distinguir ráfagas de habla y pausas de silencio
      for (size_t idx = 1; idx < instantesEnvio.size (); idx++)
        {
          double tiempoAnterior = instantesEnvio[idx - 1];
          double tiempoActual   = instantesEnvio[idx];
          double diferencia     = tiempoActual - tiempoAnterior;

          if (diferencia < UMBRAL_FIN_RAFAGA)
            {
              // CASO A: Seguimos dentro de la misma ráfaga de habla
              totalIntervalosIntraRafaga++;

              double errorRespectoA20ms = std::abs (diferencia - PERIODO_PAQUETE_VOZ);
              if (errorRespectoA20ms < TOLERANCIA_20MS)
                {
                  intervalosExactosDe20ms++;
                }
            }
          else
            {
              // CASO B: Hubo una pausa > 20,5 ms -> Terminó la ráfaga anterior y empezó otra
              // La ráfaga duró desde su primer paquete hasta el último + 20 ms del audio del último paquete
              double duracionEstaRafaga = (tiempoAnterior - inicioRafagaActual) + PERIODO_PAQUETE_VOZ;
              sumaDuracionHabla += duracionEstaRafaga;
              numPeriodosHabla++;

              // El silencio real es el hueco entre paquetes menos los 20 ms que duró el último paquete
              double duracionEsteSilencio = diferencia - PERIODO_PAQUETE_VOZ;
              sumaDuracionSilencio += duracionEsteSilencio;
              numPeriodosSilencio++;

              // Actualizamos el inicio de la nueva ráfaga de habla
              inicioRafagaActual = tiempoActual;
            }
        }
    }

  // 5. CÁLCULO DE LAS MEDIAS FINALES (EVITANDO DIVISIONES POR CERO)
  double mediaHabla = 0.0;
  if (numPeriodosHabla > 0)

    {
      mediaHabla = sumaDuracionHabla / numPeriodosHabla;
    }

  double mediaSilencio = 0.0;
  if (numPeriodosSilencio > 0)
    {
      mediaSilencio = sumaDuracionSilencio / numPeriodosSilencio;
    }

  double porcentajeActividad = 0.0;
  if (tiempoTotalObservado > 0.0)
    {
      double tiempoTotalHablando = totalPaquetesVoz * PERIODO_PAQUETE_VOZ;
      porcentajeActividad = 100.0 * (tiempoTotalHablando / tiempoTotalObservado);
    }

  // 6. COMPROBACIONES DE VERIFICACIÓN (CRITERIOS DE LA MEMORIA)

  // Comprobación 1: Dentro de una ráfaga, el 100 % de los intervalos deben ser de 20 ms
  bool intervalosCorrectos = (totalIntervalosIntraRafaga > 0)
                             && (intervalosExactosDe20ms == totalIntervalosIntraRafaga);
  Comprueba ("V1 intervalo entre paquetes de voz",
             "20 ms en todos",
             std::to_string (intervalosExactosDe20ms) + " de " + std::to_string (totalIntervalosIntraRafaga),
             intervalosCorrectos);

  // Comprobación 2: Duración media del periodo de habla = 1,0 s (+/- 10 %, es decir, margen 0,10 s)
  // Se admite un 10 % porque OnOffApplication completa siempre el último paquete de 20 ms antes de parar
  bool hablaCorrecta = std::abs (mediaHabla - 1.0) < 0.10;
  Comprueba ("V1 duración media del habla",
             "1,0 s (+/- 10 %)",
             Num (mediaHabla, 3) + " s",
             hablaCorrecta);

  // Comprobación 3: Duración media del periodo de silencio = 1,35 s (+/- 10 %, margen 0,135 s)
  bool silencioCorrecto = std::abs (mediaSilencio - 1.35) < 0.135;
  Comprueba ("V1 duración media del silencio",
             "1,35 s (+/- 10 %)",
             Num (mediaSilencio, 3) + " s",
             silencioCorrecto);

  // Comprobación 4: Factor de actividad = 1,0 / (1,0 + 1,35) = 42,5 % (+/- 2 puntos porcentuales)
  bool actividadCorrecta = std::abs (porcentajeActividad - 42.5) < 2.0;
  Comprueba ("V1 actividad de la voz",
             "42,5 % (+/- 2 puntos)",
             Num (porcentajeActividad, 1) + " %",
             actividadCorrecta);
}

// V2 y V3. Sin descargas no hay congestión: el retardo es el de los enlaces
// y el vídeo llega a su tasa nominal, sin pérdidas

void
Validador::PruebaSinCongestion ()
{
  Parametros par = m_referencia;
  par.personas = 2;              // voz y vídeo, sin descargas, con 3 habría descargas TCP
  NS_LOG_INFO ("-- V2/V3. Sin congestión (P = 2, sin descargas)");
  Resultado res = Escenario (par, this);

  /* V2: Divide el total de paquetes de vídeo recibidos entre el número de flujos (res.videos)
  // y el tiempo de medición (ventana), comprobando que coincide con la tasa teórica
  // [TasaVídeo (bps) / TamañoPaquete (bits) ]. */
  double ventana = (par.tSim - par.tCalent).GetSeconds ();
  double paqPorSegundo = m_paquetesVideo / (res.videos * ventana);
  double esperadoVideo = par.tasaVideo.GetBitRate () / (TAM_VIDEO * 8.0);
  Comprueba ("V2 paquetes de vídeo por flujo", Num (esperadoVideo, 1) + " paquetes/s (+/- 0,5 %)",
             Num (paqPorSegundo, 1) + " paquetes/s",
             std::abs (paqPorSegundo - esperadoVideo) < 0.005 * esperadoVideo);


  // V3: Calcula el retardo físico mínimo teórico cuando no hay colas    

  // Retardo: 30 ms + transmisión en los dos enlaces de 1 Gbps y en el de
  // 100 Gbps + propagación de los dos cables de 1 us
  // 2 * (bits/acceso) por atravesar 2 enlaces de acceso de 1Gbps (
  // vivienda <-> Conumtador y Router <-> Troncal)
  // 1 * (bits / inet) por atravesar el enlace troncal de 100 Gbps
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

/* Validador::PruebaFullDuplex
// Qué hace: Crea un escenario de prueba aislado con solo 2 ordenadores unidos por la clase
// Conmutador a 1 Gbps. Rellena la caché ARP de antemano (PopulateNeighborCache) para no perder paquetes
// durante la resolución ARP inicial, y pone a ambos equipos a enviarse 900 Mbps UDP el uno al otro
// simultáneamente.
// Qué verifica (V7): Que ambos reciben 900 Mbps (ab y ba), demostrando que el conmutador opera en modo full-duplex real (capacidad agregada de 1800 Mbps sin colisiones CSMA).
*/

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


/* Validador::PruebasReferencia
// V4, V5, V6 y V8: sobre el escenario de referencia con FIFO

// V4 (Dimensionamiento de búfer): Comprueba que el tamaño de la cola en paquetes (m_tamColaRouter) 
// coincide con buferMs * capacidad / tamañoPaquete (res.tamCola), y que el tiempo máximo 
// de espera medido (m_permanencia.Max()) nunca supera los buferMs configurados.

// V5 (Conservación de paquetes): Verifica que m_enviadosUdp == m_recibidosUdp + m_descartesUdp 
// (no se crean ni desaparecen paquetes por errores de código).

// V6 (Nivel 2 del conmutador): Verifica que !m_conmutadorConIp (no tiene capa IP) y 
// que tiene conectados exactamente (2 + NUM_VIVIENDAS * par.personas) dispositivos 
// (el puente interno, el router y todos los usuarios).

// V8 (Eficiencia TCP): Calcula cuánto ancho de banda dejan libre el vídeo (videoIp) y la voz (vozIp) 
// en el enlace compartido (capacidadSR), lo multiplica por la eficiencia de cabecera TCP 
// (1460 bytes de datos / 1500 bytes de paquete IP) y comprueba que el goodput TCP obtenido 
// (res.goodput) aprovecha el 100% de esa capacidad sobrante.
*/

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

/* Validador::Validacion
// Decide si debe validar las 3 disciplinas de cola de la memoria 
// o solo la que se haya pasado por línea de comandos.
*/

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

      /* Repite la simulación completa m_muestras veces
      // y va guardando cada métrica en objetos Punto.
      */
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

          /* En todas las muestras promedia el retardo de voz y el goodput TCP por tramos de 5 s 
          // para imprimir al final la evolución del periodo transitorio.
          */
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

      /* Función lambda local que formatea cada resultado mostrando la media (p.Valor()) y 
      si hay más de una muestra, el intervalo de confianza al 95% calculado con la 
      distribución t de Student.
      */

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
      /* FIFO: Valida que NO cumple QoS porque las descargas TCP llenan el búfer
      // y disparan el retardo de la voz por encima de 100 ms (bufferbloat).
      //
      // pfifo_fast: Valida que SÍ cumple QoS porque clasifica la voz en la banda de máxima prioridad
      //  (banda 0), manteniendo su retardo cerca de los 30 ms teóricos.
      // FQ-CoDel: Valida que SÍ cumple QoS y además mantiene el retardo medio en la cola del router
      //  por debajo de 5.0 ms (el parámetro Target por defecto de CoDel).
      */
      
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

  /* Tabla cronológica en bloques de 5s ostrando cómo el retardo de la voz va subiendo a medida 
  // que las conexiones TCP abren su ventana de congestión y llenan la cola FIFO
  //  justificando visualmente el tiempo de calentamiento
  */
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
