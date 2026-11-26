#include "conmutador.h"
#include "ns3/simple-net-device-helper.h"
#include "ns3/simple-net-device.h"
#include "ns3/queue.h"
#include "ns3/log.h"
#include "ns3/string.h"

using namespace ns3;

NS_LOG_COMPONENT_DEFINE ("Conmutador");

// Búfer fijo de cada puerto del conmutador (paquetes)
#define BUFER_PUERTO 100
// MTU Ethernet (SimpleNetDevice usa 65535 por defecto)
#define MTU_ETHERNET 1500
// Retardo de propagación del cableado del edificio
#define RETARDO_CABLE "1us"


TypeId
Conmutador::GetTypeId()
{
  static TypeId tid =
    TypeId("ns3::Conmutador")
    .SetParent<Node>()
    .SetGroupName("Network")
    .AddConstructor<Conmutador>();

  return tid;
}

Conmutador::Conmutador () :
  Node()
{
  NS_LOG_FUNCTION_NOARGS ();

  m_deviceFactory.SetTypeId("ns3::BridgeNetDevice");
  gestor = m_deviceFactory.Create<BridgeNetDevice>();
  AddDevice (gestor);
}

// Crea un enlace full-dúplex entre dos nodos y devuelve sus dispositivos
static NetDeviceContainer
CreaEnlace (Ptr<Node> conmutador, Ptr<Node> otro, DataRate capacidad)
{
  SimpleNetDeviceHelper h_enlace;
  h_enlace.SetDeviceAttribute ("DataRate", DataRateValue (capacidad));
  h_enlace.SetChannelAttribute ("Delay", TimeValue (Time (RETARDO_CABLE)));
  // Cola del dispositivo de 1 paquete: en los nodos con pila IP el encolado
  // se produce en la capa de control de tráfico (QueueDisc)
  h_enlace.SetQueue ("ns3::DropTailQueue", "MaxSize", StringValue ("1p"));

  NetDeviceContainer local = h_enlace.Install (NodeContainer (conmutador, otro));
  local.Get (0)->SetMtu (MTU_ETHERNET);
  local.Get (1)->SetMtu (MTU_ETHERNET);
  // El puerto del conmutador no tiene pila IP: su búfer es la cola del
  // propio dispositivo
  DynamicCast<SimpleNetDevice> (local.Get (0))->GetQueue ()
    ->SetMaxSize (QueueSize (QueueSizeUnit::PACKETS, BUFER_PUERTO));
  return local;
}

void
Conmutador::Connect (Ptr<Conmutador> conm2, DataRate capacidad)
{
  NS_LOG_FUNCTION (conm2 << capacidad);

  NetDeviceContainer local = CreaEnlace (this, conm2, capacidad);
  DynamicCast<SimpleNetDevice> (local.Get (1))->GetQueue ()
    ->SetMaxSize (QueueSize (QueueSizeUnit::PACKETS, BUFER_PUERTO));
  // Añadimos los dispositivos creados a ambos conmutadores
  AddBridgedPort (local.Get (0));
  conm2->AddBridgedPort (local.Get (1));
}

NetDeviceContainer
Conmutador::Add (NodeContainer nodos, DataRate capacidad)
{
  NS_LOG_FUNCTION (capacidad);

  NetDeviceContainer dispositivos;

  for (NodeContainer::Iterator indice = nodos.Begin ();
       indice != nodos.End ();
       indice++)
    {
      // Creamos un enlace full-dúplex entre el conmutador y el nodo externo
      NetDeviceContainer local = CreaEnlace (this, *indice, capacidad);
      // Añadimos el dispositivo creado en el conmutador al puente
      gestor->AddBridgePort (local.Get (0));
      dispositivos.Add (local.Get (1));
    }

  return dispositivos;
}
