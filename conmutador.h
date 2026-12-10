// Conmutador del profesor, adaptado para el proyecto:
//  - Los enlaces se crean con SimpleNetDevice/SimpleChannel en lugar de CSMA,
//    porque el canal CSMA de ns-3 es semidúplex (la subida y la bajada
//    compartirían la capacidad del enlace).
//  - La capacidad del enlace se pasa como parámetro a Add y Connect.
//  - Cada puerto del conmutador tiene un búfer DropTail fijo (BUFER_PUERTO).

#ifndef CONMUTADOR_H
#define CONMUTADOR_H

#include "ns3/node.h"
#include "ns3/node-container.h"
#include "ns3/net-device-container.h"
#include "ns3/bridge-net-device.h"
#include "ns3/object-factory.h"
#include "ns3/data-rate.h"

using namespace ns3;

class Conmutador : public Node
{
public:
  static TypeId GetTypeId();
  Conmutador ();

  // Para conectar dos conmutadores
  void
    Connect (Ptr<Conmutador>, DataRate capacidad);
  inline void
    AddBridgedPort (Ptr<NetDevice> dev_conm)
  {
    gestor->AddBridgePort (dev_conm);
  }
  // Para conectar elementos a conmutadores
  NetDeviceContainer
    Add     (NodeContainer, DataRate capacidad);
  inline NetDeviceContainer
    Add     (Ptr<Node> a, DataRate capacidad)
  {
    return Add (NodeContainer (a), capacidad);
  }
  // Puerto del conmutador asociado al último elemento conectado
  inline Ptr<NetDevice>
    UltimoPuerto ()
  {
    return GetDevice (GetNDevices () - 1);
  }

 private:
  ObjectFactory m_deviceFactory; //!< Object factory
  Ptr<BridgeNetDevice> gestor;
};

#endif // CONMUTADOR_H
