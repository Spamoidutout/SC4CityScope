#pragma once
// Minimal freestanding types for the SC4 interface declarations (no CRT/STL).
typedef unsigned char uint8_t;
typedef unsigned short uint16_t;
typedef unsigned int uint32_t;
typedef signed int int32_t;
typedef unsigned long long uint64_t;
typedef signed long long int64_t;
typedef int intptr_t;
typedef unsigned int uintptr_t;
typedef unsigned int size_t;
static_assert(sizeof(void*) == 4, "32-bit only");

struct cS3DVector3 { float fX, fY, fZ; };
template <typename T> class SC4Rect;
template <typename T> class SC4List;
namespace std { template <typename T> class set; }

static const uint32_t GZIID_cIGZUnknown = 1;
static const uint32_t GZIID_cISC4App = 0x26CE01C0;
static const uint32_t GZIID_cISC4Occupant = 0x26bb767e;
static const uint32_t GZIID_cISC4OccupantFilter = 0x46a80026;
static const uint32_t GZIID_cISC4PropOccupant = 0xe9793a65;
static const uint32_t GZIID_cIGZCOMDirector = 0xA21EE941;
static const uint32_t GZIID_cIGZFrameWorkHooks = 0x03FA40BF;

class SC4Preferences;
class SC4String;
class SC4VideoPreferences;
class cBoxArray;
class cGZCOMLibrary;
class cIGZApp;
class cIGZCOMLibrary;
class cIGZCheatCodeManager;
class cIGZCmdLine;
class cIGZDate;
class cIGZExceptionNotification;
class cIGZGimexFactory;
class cIGZIStream;
class cIGZOStream;
class cIGZPersistDBSegment;
class cIGZSystemService;
class cIGZWin;
class cISC424HourClock;
class cISC43DPlaceableObject;
class cISC4AdvisorSystem;
class cISC4AirportDeveloper;
class cISC4AuraSimulator;
class cISC4AutomataControllerManager;
class cISC4AutomataManager;
class cISC4AutomataScriptSystem;
class cISC4BudgetSimulator;
class cISC4BuildingDevelopmentSimulator;
class cISC4CitySituationManager;
class cISC4CivicBuildingSimulator;
class cISC4CommercialSimulator;
class cISC4CrimeSimulator;
class cISC4DemandSimulator;
class cISC4Demolition;
class cISC4DisasterLayer;
class cISC4DispatchManager;
class cISC4EffectsManager;
class cISC4FeatureManager;
class cISC4FireProtectionSimulator;
class cISC4FlammabilitySimulator;
class cISC4FloraSimulator;
class cISC4HistoryWarehouse;
class cISC4IndustrialSimulator;
class cISC4LandValueSimulator;
class cISC4LandfillDeveloper;
class cISC4LotConfigurationManager;
class cISC4LotDeveloper;
class cISC4LotManager;
class cISC4MySimAgentSimulator;
class cISC4Nation;
class cISC4NeighborsSimulator;
class cISC4NetworkLotManager;
class cISC4NetworkManager;
class cISC4OrdinanceSimulator;
class cISC4ParkManager;
class cISC4PlumbingSimulator;
class cISC4PoliceSimulator;
class cISC4PollutionSimulator;
class cISC4PowerSimulator;
class cISC4PropDeveloper;
class cISC4PropManager;
class cISC4Region;
class cISC4RegionalCity;
class cISC4RenderProperties;
class cISC4ResidentialSimulator;
class cISC4SeaportDeveloper;
class cISC4Simulator;
class cISC4TractDeveloper;
class cISC4TrafficSimulator;
class cISC4TutorialSystem;
class cISC4WeatherSimulator;
class cISC4ZoneDeveloper;
class cISC4ZoneManager;
class cISCLua;
class cISCPropertyHolder;
class cISCStringDetokenizer;
class cISLWinLocationSaver;
class cISTESurfaceWater;
class cISTETerrain;
class cSC4PropPlacementProperties;

// cIGZBuffer support types (from gzcom-dll cIGZBuffer.h)
class cRZRect;
class cIGZBufferHardwareCache;
class cGZBufferColorType
{
public:
	enum eColorType
	{
		Null, AutoFromScreenFormat, Unknown_RGB8, AutoFromScreenFormat16,
		R5G5B5 = 4, R5G6B5 = 5, A1R5G5B5 = 6, A4R4G4B4 = 7, R8G8B8 = 8, A8R8G8B8 = 9,
	};
	eColorType bufferType;
	uint32_t bitsPerPixel;
};

static const uint32_t GZIID_cIGZMessageTarget2 = 0x452294AA;
static const uint32_t GZIID_cIGZSystemService = 0x287FB697;
class cIGZMessageTarget;
class cIGZSerializable;
static const uint32_t GZIID_cIGZString = 0x089B7DC8;

// Region traversal support types
template <typename T> class SC4Vector;
class cISC4NeighborConnection;
class cISC4NeighborDeal;
class SC4NewCityPreferences;
class cGZMessage;
class cIGZDate;
class cIGZMessage2;
class cIGZMessageTarget2;
static const uint32_t GZIID_cIGZWinMessageFilter = 0xC6AE7085;
static const uint32_t GZIID_cIGZMessage2Standard = 0x65297976;
static const uint32_t GZCLSID_cRZMessage2Standard = 0x46DF45E7;
