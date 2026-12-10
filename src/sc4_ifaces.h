// Generated from gzcom-dll headers (LGPL 2.1) by tools/gen_ifaces.py.
// Only the vtable order matters; STL/SC4 container parameter types are opaque placeholders.
#pragma once
#include "sc4_types.h"

class cIGZUnknown;
class cIGZString;
class cIGZCOM;
class cIGZFrameWork;
class cIGZCOMDirector;
class cIGZFrameWorkHooks;
class cISC4App;
class cISC4City;
class cISC4Occupant;
class cISC4OccupantFilter;
class cISC4OccupantManager;
class cISC4PropOccupant;
class cIGZBuffer;
class cIGZMessage2;
class cIGZMessage2Standard;
class cIGZMessageTarget2;
class cIGZMessageServer2;
class cIGZCheatCodeManager;
class cIGZSystemService;
class cISC4Region;
class cISC4RegionalCity;
class cISC4Simulator;
class cIGZWinMessageFilter;

class cIGZUnknown
{
	public:
		virtual bool QueryInterface(uint32_t riid, void** ppvObj) = 0;
		virtual uint32_t AddRef(void) = 0;
		virtual uint32_t Release(void) = 0;
};

class cIGZString : public cIGZUnknown
{
	public:
		virtual uint32_t FromChar(char const* pszSource) = 0;
		virtual uint32_t FromChar(char const* pszSource, uint32_t dwLength) = 0;
		virtual char const* ToChar(void) const = 0;
		virtual char const* Data(void) const = 0;
		virtual uint32_t Strlen(void) const = 0;
		virtual bool IsEqual(cIGZString const* szOther, bool bCaseSensitive) const = 0;
		virtual bool IsEqual(cIGZString const& szOther, bool bCaseSensitive) const = 0;
		virtual bool IsEqual(char const* pszOther, uint32_t dwLength, bool bCaseSensitive) const = 0;
		virtual int32_t CompareTo(cIGZString const& szOther, bool bCaseSensitive) const = 0;
		virtual int32_t CompareTo(char const* pszOther, uint32_t dwLength, bool bCaseSensitive) const = 0;
		virtual cIGZString& operator=(cIGZString const& szOther) = 0;
		virtual int32_t Copy(cIGZString const& szOther) = 0;
		virtual int32_t Resize(uint32_t dwNewSize) = 0;
		virtual cIGZString* Append(char const* pszOther, uint32_t dwLength) = 0;
		virtual cIGZString* Append(cIGZString const& szOther) = 0;
		virtual cIGZString* Insert(uint32_t dwPos, char const* pszOther, uint32_t dwLength) = 0;
		virtual cIGZString* Insert(uint32_t dwPos, cIGZString const& szOther) = 0;
		virtual cIGZString* Replace(uint32_t dwStartPos, char const* pszOther, uint32_t dwLength) = 0;
		virtual cIGZString* Replace(uint32_t dwStartPos, cIGZString const& szOther) = 0;
		virtual cIGZString* Erase(uint32_t dwStartPos, uint32_t dwEndPos) = 0;
		virtual int32_t Find(char const* pszOther, uint32_t dwPos, bool bCaseSensitive) const = 0;
		virtual int32_t Find(cIGZString const& szOther, uint32_t dwPos, bool bCaseSensitive) const = 0;
		virtual int32_t RFind(char const* pszOther, uint32_t dwPos, bool bCaseSensitive) const = 0;
		virtual int32_t RFind(cIGZString const& szOther, uint32_t dwPos, bool bCaseSensitive) const = 0;
		virtual cIGZString* Sprintf(char const* pszFormat, ...) = 0;
};

class cIGZCOM : public cIGZUnknown
{
	public:
		virtual bool GetClassObject(uint32_t clsid, uint32_t iid, void** ppvObj) = 0;
		virtual cIGZFrameWork* FrameWork() = 0;
		virtual bool AddLibrary(const cIGZString& sPath) = 0;
		virtual void FreeUnusedLibraries() = 0;
		virtual bool CreateGuid(uint32_t* pGuid) = 0;
		virtual bool CreateGuids(uint32_t pGuidArray[], uint32_t nCount) = 0;
		virtual bool RealInit() = 0;
		virtual void RealShutdown() = 0;
		virtual cIGZSystemService* SetServiceRunning(bool bRunning) = 0;
		typedef bool(*GZCOMLibraryIterationFunction)(cGZCOMLibrary*, void*);
		virtual uint32_t EnumerateLibraries(cIGZCOMLibrary* pLibraries[], uint32_t& nCount) = 0;
		virtual void EnumerateLibraries(GZCOMLibraryIterationFunction iterationFunction, void* pContext) = 0;
};

class cIGZFrameWork : public cIGZUnknown
{
	public:
		enum FrameworkState
		{
			kStatePreFrameWorkInit = 1,
			kStatePreAppInit = 3,
			kStatePostAppInit = 6,
			kStatePreAppShutdown = 10,
			kStatePostAppShutdown = 11,
			kStatePostSystemServiceShutdown = 12
		};
		enum tStreamType : int32_t
		{
			kStreamTypeStandardOutput = 0,
			kStreamTypeStandardError = 1,
			kStreamTypeStandardInput = 2,
		};
		virtual bool AddSystemService(cIGZSystemService* pService) = 0;
		virtual bool RemoveSystemService(cIGZSystemService* pService) = 0;
		virtual bool GetSystemService(uint32_t srvid, uint32_t riid, void** ppService) = 0;
		virtual bool EnumSystemServices(void* enumerator, cIGZUnknown* pUnknown, uint32_t dwUnknown) = 0;
		virtual bool AddHook(cIGZFrameWorkHooks* pHooks) = 0;
		virtual bool RemoveHook(cIGZFrameWorkHooks* pHooks) = 0;
		virtual bool AddToTick(cIGZSystemService* pService) = 0;
		virtual bool RemoveFromTick(cIGZSystemService* pService) = 0;
		virtual bool AddToOnIdle(cIGZSystemService* pService) = 0;
		virtual bool RemoveFromOnIdle(cIGZSystemService* pService) = 0;
		virtual int32_t GetOnIdleInterval(void) = 0;
		virtual bool SetOnIdleInterval(int32_t nInterval) = 0;
		virtual bool OnTick(uint32_t dwTimeElapsed) = 0;
		virtual bool OnIdle(uint32_t unknown1) = 0;
		virtual bool IsTickEnabled(void) = 0;
		virtual void ToggleTick(bool bTick) = 0;
		virtual void Quit(int32_t nQuitReason) = 0;
		virtual void AbortiveQuit(int32_t nQuitReason) = 0;
		virtual cIGZCmdLine* CommandLine(void) = 0;
		virtual bool IsInstall(void) = 0;
		virtual cIGZCOM* GetCOMObject(void) = 0;
		virtual FrameworkState GetState(void) = 0;
		virtual void* GetDebugStream(void) = 0;
		virtual int32_t DefaultDebugStream(void) = 0;
		virtual int32_t DebugStream(void) = 0;
		virtual bool SetDebugStream(void* pIGZDebugStream) = 0;
		virtual bool SetDebugLevel(int32_t nLevel) = 0;
		virtual int32_t GetDebugLevel(void) = 0;
		virtual cIGZOStream* StdOut(void) = 0;
		virtual cIGZOStream* StdErr(void) = 0;
		virtual cIGZIStream* StdIn(void) = 0;
		virtual bool GetStream(tStreamType type, uint32_t riid, void** ppvObj) = 0;
		virtual bool SetStream(tStreamType type, cIGZUnknown* pUnknown) = 0;
		virtual bool SetApplication(cIGZApp* const pIGZApp) = 0;
		virtual cIGZApp* const Application(void) = 0;
		virtual void ReportException(char const* szExcText) = 0;
		virtual cIGZExceptionNotification* ExceptionNotificationObj(void) = 0;
};

class cIGZCOMDirector : public cIGZUnknown
{
	public:
		typedef void(*ClassObjectEnumerationCallback)(uint32_t clsid, uint32_t reserved, void* pContext);
		virtual bool InitializeCOM(cIGZCOM* pCOM, const cIGZString& sLibraryPath) = 0;
		virtual bool OnStart(cIGZCOM* pCOM) = 0;
		virtual void EnumClassObjects(ClassObjectEnumerationCallback pCallback, void* pContext) = 0;
		virtual bool GetClassObject(uint32_t rclsid, uint32_t riid, void** ppvObj) = 0;
		virtual bool CanUnloadNow(void) = 0;
		virtual bool OnUnload(void) = 0;
		virtual uint32_t RefCount(void) = 0;
		virtual uint32_t RemoveRef(void) = 0;
		virtual cIGZFrameWork* FrameWork(void) = 0;
		virtual cIGZCOM* GZCOM(void) = 0;
		virtual void AddDirector(cIGZCOMDirector* pCOMDirector) = 0;
		virtual bool GetLibraryPath(cIGZString& sLibraryPath) = 0;
		virtual uint32_t GetHeapAllocatedSize(void) = 0;
};

class cIGZFrameWorkHooks : public cIGZUnknown
{
	public:
		virtual bool PreFrameWorkInit(void) = 0;
		virtual bool PreAppInit(void) = 0;
		virtual bool PostAppInit(void) = 0;
		virtual bool PreAppShutdown(void) = 0;
		virtual bool PostAppShutdown(void) = 0;
		virtual bool PostSystemServiceShutdown(void) = 0;
		virtual bool AbortiveQuit(void) = 0;
		virtual bool OnInstall(void) = 0;
};

class cISC4App : public cIGZUnknown
{
	public:
		virtual bool OnIdle(uint32_t unknown1) = 0;
		virtual bool RunMessageServerPump(uint32_t dwMinMessages, uint32_t dwMaxMessages, uint32_t dwMaxTime) = 0;
		virtual bool RunMessageServer2Pump(uint32_t dwMinMessages, uint32_t dwMaxMessages, uint32_t dwMaxTime) = 0;
		virtual bool RequestNewCity(intptr_t pCity) = 0;
		virtual bool RequestLoadCity(void) = 0;
		virtual bool RequestCloseCity(bool bShowConfirmPrompt) = 0;
		virtual bool RequestSaveCity(bool bShowNotif, bool bFastSave) = 0;
		virtual bool RequestQuit(bool bShowDialog, bool bSaveFirst) = 0;
		virtual bool RequestQuitFromRegion(bool bShowDialog) = 0;
		virtual bool RequestGoToRegionView(bool bShowDialog) = 0;
		virtual bool LoadCity(cIGZString& szString, intptr_t pCityOut) = 0;
		virtual bool CloseCity(void) = 0;
		virtual bool SaveCity(bool bFastSave) = 0;
		virtual bool SaveCity(cIGZString const& szName, bool bFastSave) = 0;
		virtual bool SavePreferences(void) = 0;
		virtual bool EnableFullGamePauseOnAppFocusLoss(bool bEnable) = 0;
		virtual bool ApplyVideoPreferences(SC4VideoPreferences const& sPreferences) = 0;
		virtual bool GetAutoVideoPreferences(SC4VideoPreferences& pPreferencesOut) = 0;
		virtual bool GetDebugFunctionalityEnabled(void) = 0;
		virtual cISC4App* SetDebugFunctionalityEnabled(bool bEnabled) = 0;
		virtual bool GetPopupDialogsEnabled(void) = 0;
		virtual cISC4App* SetPopupDialogsEnabled(bool bEnabled) = 0;
		virtual int32_t GetAppState(void) = 0;
		virtual cIGZWin* GetMainWindow(void) = 0;
		virtual bool GetAppName(cIGZString& szNameOut) = 0;
		virtual bool GetAppIniFileName(cIGZString& szPathOut) = 0;
		virtual bool GetAppIniFilePath(cIGZString& szPathOut) = 0;
		virtual bool GetAppPreferencesFileName(cIGZString& szPathOut) = 0;
		virtual bool GetAppPreferencesFilePath(cIGZString& szPathOut) = 0;
		virtual cISC4FeatureManager* GetFeatureManager(void) = 0;
		virtual cIGZCheatCodeManager* GetCheatCodeManager(void) = 0;
		virtual cISC4Nation* GetNation(void) = 0;
		virtual cISC4Region* GetRegion(void) = 0;
		virtual cISC4RegionalCity* GetRegionalCity(void) = 0;
		virtual cISC4City* GetCity(void) = 0;
		virtual SC4Preferences* GetPreferences(void) = 0;
		virtual intptr_t GetNewCitySpecification(void) = 0;
		virtual intptr_t GetDebugConsole(void) = 0;
		virtual cIGZGimexFactory* GetGimexFactory(void) = 0;
		virtual cISCStringDetokenizer* GetStringDetokenizer(void) = 0;
		virtual cISLWinLocationSaver* GetWinLocationSaver(void) = 0;
		virtual cISC4RenderProperties* GetRenderProperties(void) = 0;
		virtual SC4String* GetExceptionReportsDirectory2(void) const = 0;
		virtual intptr_t GetGlyphTextureManager(void) = 0;
		virtual cISCLua* GetLuaInterpreter(void) = 0;
		virtual SC4String* GetExceptionReportsDirectory3(void) const = 0;
		virtual intptr_t GetTutorialRegistry(void) = 0;
		virtual bool IsRunFirstTimeAfterInstall(void) = 0;
		virtual bool GetAppDirectory(cIGZString& szPathOut) = 0;
		virtual bool GetCDAppDirectory(cIGZString& szPathOut) = 0;
		virtual bool GetDataDirectory(cIGZString& szPathOut, int32_t index) = 0;
		virtual bool GetCDDataDirectory(cIGZString& szPathOut, int32_t index) = 0;
		virtual bool GetPluginDirectory(cIGZString& szPathOut) = 0;
		virtual bool GetCDPluginDirectory(cIGZString& szPathOut) = 0;
		virtual bool GetSkuSpecificDirectory(cIGZString& szPathOut) = 0;
		virtual bool GetUserDataDirectory(cIGZString& szPathOut) = 0;
		virtual bool GetUserPluginDirectory(cIGZString& szPathOut) = 0;
		virtual bool GetRegionsDirectory(cIGZString& szPathOut) = 0;
		virtual bool GetMySimDirectory(cIGZString& szPathOut) = 0;
		virtual bool GetAlbumDirectory(cIGZString& szPathOut) = 0;
		virtual bool GetHTTPCacheDirectory(cIGZString& szPathOut) = 0;
		virtual bool GetTempDirectory(cIGZString& szPathOut) = 0;
		virtual bool GetExceptionReportsDirectory(cIGZString& szPathOut) = 0;
		virtual bool GetTestScriptDirectory(cIGZString& szPathOut) = 0;
		virtual bool AddDynamicLibraryByName(cIGZString const& sName, cIGZString* pBasePath, bool bIgnoreINI) = 0;
		virtual bool AddDynamicLibraryByPath(cIGZString const& sPath, bool bIgnoreINI) = 0;
		typedef bool (*ShutdownCallback)(void*);
		virtual bool RegisterShutdownCallbackFunction(ShutdownCallback pfCallback, void* pUnknown) = 0;
		virtual bool UnregisterShutdownCallbackFunction(ShutdownCallback pfCallback, void* pUnknown) = 0;
};

class cISC4City : public cIGZUnknown
{
	public:
		virtual bool Init(void) = 0;
		virtual bool Shutdown(void) = 0;
		virtual uint32_t GetCitySerialNumber(void) = 0;
		virtual cISC4City* SetCitySerialNumber(uint32_t dwSerial) = 0;
		virtual uint32_t GetNewOccupantSerialNumber(void) = 0;
		virtual bool GetOriginalLanguageAndCountry(uint32_t& dwLanguage, uint32_t& dwCountry) = 0;
		virtual bool GetLastLanguageAndCountry(uint32_t& dwLanguage, uint32_t& dwCountry) = 0;
		virtual bool GetCitySaveFilePath(cIGZString& szPath) = 0;
		virtual bool SetCitySaveFilePath(cIGZString const& szPath) = 0;
		virtual bool GetCityName(cIGZString& szPath) = 0;
		virtual bool SetCityName(cIGZString const& szPath) = 0;
		virtual bool GetCityNameChanged(void) = 0;
		virtual cISC4City* SetCityNameChanged(bool bToggle) = 0;
		virtual bool GetMayorName(cIGZString& szName) = 0;
		virtual bool SetMayorName(cIGZString const& szName) = 0;
		virtual bool GetCityDescription(cIGZString& szDescription) = 0;
		virtual bool SetCityDescription(cIGZString const& szDescription) = 0;
		virtual uint32_t GetBirthDate(void) = 0;
		virtual cISC4City* SetBirthDate(uint32_t dwDate) = 0;
		virtual bool GetEstablished(void) = 0;
		virtual bool SetEstablished(bool bEstablished) = 0;
		virtual int32_t GetDifficultyLevel(void) = 0;
		virtual cISC4City* SetDifficultyLevel(int32_t dwLevel) = 0;
		virtual void GetWorldPosition(float& fLongitude, float& fLatitude) = 0;
		virtual void SetWorldPosition(float fLongitude, float fLatitude) = 0;
		virtual float GetWorldBaseElevation(void) = 0;
		virtual cISC4City* SetWorldBaseElevation(float fElevation) = 0;
		virtual int32_t GetWorldHemisphere(void) = 0;
		virtual cISC4Demolition* GetDemolitionUtility(void) = 0;
		virtual cISC4HistoryWarehouse* GetHistoryWarehouse(void) = 0;
		virtual cISC4LotManager* GetLotManager(void) = 0;
		virtual cISC4OccupantManager* GetOccupantManager(void) = 0;
		virtual cISC4PropManager* GetPropManager(void) = 0;
		virtual cISC4ZoneManager* GetZoneManager(void) = 0;
		virtual cISC4LotConfigurationManager* GetLotConfigurationManager(void) = 0;
		virtual cISC4NetworkManager* GetNetworkManager(void) = 0;
		virtual cISC4DispatchManager* GetDispatchManager(void) = 0;
		virtual intptr_t GetTrafficNetwork(void) = 0;
		virtual cISC4PropDeveloper* GetPropDeveloper(void) = 0;
		virtual cISC4NetworkLotManager* GetNetworkLotManager(void) = 0;
		virtual cISC4AutomataManager* GetVehicleManager(void) = 0;
		virtual cISC4AutomataManager* GetPedestrianManager(void) = 0;
		virtual cISC4AutomataManager* GetAircraftManager(void) = 0;
		virtual cISC4AutomataManager* GetWatercraftManager(void) = 0;
		virtual cISC4AutomataControllerManager* GetAutomataControllerManager(void) = 0;
		virtual cISC4AutomataScriptSystem* GetAutomataScriptSystem(void) = 0;
		virtual cISC4CitySituationManager* GetCitySituationManager(void) = 0;
		virtual cISC4Simulator* GetSimulator(void) = 0;
		virtual cISC4AuraSimulator* GetAuraSimulator(void) = 0;
		virtual cISC4BudgetSimulator* GetBudgetSimulator(void) = 0;
		virtual cISC4BuildingDevelopmentSimulator* GetBuildingDevelopmentSimulator(void) = 0;
		virtual cISC4CommercialSimulator* GetCommercialSimulator(void) = 0;
		virtual cISC4CrimeSimulator* GetCrimeSimulator(void) = 0;
		virtual cISC4DemandSimulator* GetDemandSimulator(void) = 0;
		virtual cISC4FireProtectionSimulator* GetFireProtectionSimulator(void) = 0;
		virtual cISC4FlammabilitySimulator* GetFlammabilitySimulator(void) = 0;
		virtual cISC4FloraSimulator* GetFloraSimulator(void) = 0;
		virtual cISC4IndustrialSimulator* GetIndustrialSimulator(void) = 0;
		virtual cISC4LandValueSimulator* GetLandValueSimulator(void) = 0;
		virtual cISC4NeighborsSimulator* GetNeighborsSimulator(void) = 0;
		virtual cISC4OrdinanceSimulator* GetOrdinanceSimulator(void) = 0;
		virtual cISC4PlumbingSimulator* GetPlumbingSimulator(void) = 0;
		virtual cISC4PoliceSimulator* GetPoliceSimulator(void) = 0;
		virtual cISC4PollutionSimulator* GetPollutionSimulator(void) = 0;
		virtual cISC4PowerSimulator* GetPowerSimulator(void) = 0;
		virtual cISC4ResidentialSimulator* GetResidentialSimulator(void) = 0;
		virtual cISC4TrafficSimulator* GetTrafficSimulator(void) = 0;
		virtual cISC4WeatherSimulator* GetWeatherSimulator(void) = 0;
		virtual cISC4MySimAgentSimulator* GetMySimAgentSimulator(void) = 0;
		virtual cISC4DisasterLayer* GetDisasterLayer(void) = 0;
		virtual cISC4CivicBuildingSimulator* GetCivicBuildingSimulator(void) = 0;
		virtual cISC4ParkManager* GetParkManager(void) = 0;
		virtual cISC4ZoneDeveloper* GetZoneDeveloper(void) = 0;
		virtual cISC4SeaportDeveloper* GetSeaportDeveloper(void) = 0;
		virtual cISC4AirportDeveloper* GetAirportDeveloper(void) = 0;
		virtual cISC4LandfillDeveloper* GetLandfillDeveloper(void) = 0;
		virtual cISC4LotDeveloper* GetLotDeveloper(void) = 0;
		virtual cISC4TractDeveloper* GetTractDeveloper(void) = 0;
		virtual cISC4AdvisorSystem* GetAdvisorSystem(void) = 0;
		virtual cISC4TutorialSystem* GetTutorialSystem(void) = 0;
		virtual cISTESurfaceWater* GetSurfaceWater(void) = 0;
		virtual cISTETerrain* GetTerrain(void) = 0;
		virtual cISC4EffectsManager* GetEffectsManager(void) = 0;
		virtual cISC424HourClock* Get24HourClock(void) = 0;
		virtual uint32_t GetCitySizeType(void) = 0;
		virtual bool SetSize(float fX, float fZ) = 0;
		virtual float SizeX(void) = 0;
		virtual float SizeZ(void) = 0;
		virtual float CellWidthX(void) = 0;
		virtual float CellWidthZ(void) = 0;
		virtual uint32_t CellCountX(void) = 0;
		virtual uint32_t CellCountZ(void) = 0;
		virtual int32_t PositionToCell(float fX, float fZ, int& cX, int& cZ) = 0;
		virtual int32_t CellCornerToPosition(int cX, int cZ, float& fX, float& fZ) = 0;
		virtual int32_t CellCenterToPosition(int cX, int cZ, float& fX, float& fZ) = 0;
		virtual bool LocationIsInBounds(float fX, float fZ) = 0;
		virtual bool CellIsInBounds(int cX, int cZ) = 0;
		virtual bool CellCornerIsInBounds(int cX, int cZ) = 0;
		virtual void ToggleSimulationMode(void) = 0;
		virtual bool IsInCityTimeSimulationMode(void) = 0;
		virtual int32_t EnableSave(void) = 0;
		virtual int32_t DisableSave(void) = 0;
		virtual bool IsSaveDisabled(void) = 0;
		virtual cISC4City* UIIncreaseLockCount(void) = 0;
		virtual int32_t UIDecreaseLockCount(void) = 0;
		virtual int32_t UIGetLockCount(void) = 0;
		virtual bool SaveObliterated(cIGZPersistDBSegment* pSegment) = 0;
};

class cISC4Occupant : public cIGZUnknown
{
	public:
		virtual bool Init(void) = 0;
		virtual bool Shutdown(void) = 0;
		virtual bool IsInitialized(void) = 0;
		virtual cISCPropertyHolder* AsPropertyHolder(void) = 0;
		virtual int32_t GetType(void) = 0;
		virtual bool GetPosition(cS3DVector3* pVector) = 0;
		virtual bool SetPosition(cS3DVector3 const* pVector) = 0;
		virtual cS3DVector3* GetBoundingBox(cS3DVector3* pTopLeftVec, cS3DVector3* pBottomRightVec) = 0;
		virtual bool GetBoundingCityCells(SC4Rect<long>& sRect) = 0;
		virtual uint32_t SetRemovalFlags(uint32_t dwFlags) = 0;
		virtual uint32_t UnsetRemovalFlags(uint32_t dwFlags) = 0;
		virtual bool CanRemove(uint32_t dwFlags) = 0;
		virtual bool PostOccupantMessage(uint32_t dwMessageID, uint32_t dwData) = 0;
		virtual uint32_t GetHighlight(void) = 0;
		virtual bool SetHighlight(uint32_t dwHighlight, bool bSendMessageNow) = 0;
		virtual uint8_t SetVisibility(bool bVisible, bool bSendMessage) = 0;
		virtual cISC43DPlaceableObject* GetPlaceableObject(void) = 0;
		virtual cISC43DPlaceableObject* GetOrCreatePlaceableObject(void) = 0;
		virtual cISC43DPlaceableObject* SetPlaceableObject(cISC43DPlaceableObject* pObject) = 0;
		virtual bool IsOccupantGroup(uint32_t dwGroup) = 0;
		virtual bool AddOccupantGroup(uint32_t dwGroup) = 0;
		virtual bool GetOccupantGroups(std::set<uint32_t>& sGroups) = 0;
		virtual bool GetOccupantManagerBBox(uint8_t* cBoxArray) = 0;
		virtual bool SetOccupantManagerBBox(uint8_t* cBoxArray) = 0;
		virtual bool GetLotTag(uint32_t& dwLotTag) = 0;
		virtual bool SetLotTag(uint32_t dwLotTag) = 0;
		virtual uint32_t SetFlag(uint32_t dwFlags) = 0;
		virtual cISC4Occupant* SetAllFlags(uint32_t dwFlags) = 0;
		virtual uint32_t ClearFlag(uint32_t dwFlags) = 0;
		virtual bool IsFlagSet(uint32_t dwFlags) = 0;
		virtual uint32_t GetFlags(void) = 0;
};

class cISC4OccupantFilter : public cIGZUnknown
{
	public:
		virtual bool IsOccupantIncluded(cISC4Occupant* pOccupant) = 0;
		virtual bool IsOccupantTypeIncluded(uint32_t dwType) = 0;
		virtual bool IsPropertyHolderIncluded(cISCPropertyHolder* pProperties) = 0;
};

class cISC4OccupantManager : public cIGZUnknown
{
	public:
		virtual bool Init(void) = 0;
		virtual bool Shutdown(void) = 0;
		virtual bool SetCitySize(float fX, float fZ) = 0;
		virtual bool GetOccupantManagerCellSizes(float& fX, float& fZ) = 0;
		virtual bool GetWorldCellCount(int& nX, int& nZ) = 0;
		virtual bool GetOccupantManagerCellCount(int& nX, int& nZ) = 0;
		virtual bool GetOccupantManagerCellBounds(int& nTL, int& nTR, int& nBL, int& nBR) = 0;
		virtual bool WorldCellToOccupantManagerCell(int nX, int nZ, int& nManagerX, int& nManagerZ) = 0;
		virtual bool OccupantManagerCellToWorldCell(int nX, int nZ, int& nWorldX, int& nWorldZ) = 0;
		virtual bool WorldCellToStandardCityCell(int nX, int nZ, int& nCityX, int& nCityZ) = 0;
		virtual bool StandardCityCellToWorldCell(int nX, int nZ, int& nWorldX, int& nWorldZ) = 0;
		virtual bool WorldCellToPosition(int nX, int nZ, float& fX, float& fZ) = 0;
		virtual bool PositionToWorldCell(float fX, float fZ, int& nX, int& nZ) = 0;
		virtual bool OccupantManagerCellToPosition(int nX, int nZ, float& fX, float& fZ) = 0;
		virtual bool PositionToOccupantManagerCell(float fX, float fZ, int& nX, int& nZ) = 0;
		virtual bool StandardCityCellToPosition(int nX, int nZ, float& fX, float& fZ) = 0;
		virtual bool PositionToStandardCityCell(float fX, float fZ, int& nX, int& nZ) = 0;
		virtual bool InsertOccupant(cISC4Occupant* pOccupant, uint32_t dwMsgData) = 0;
		virtual bool RemoveOccupant(cISC4Occupant*, bool bShutOccupantDown, uint32_t dwMsgData) = 0;
		virtual bool RemoveOccupants(int32_t dwUnknown, bool bShutOccupantsDown, uint32_t dwMsgData) = 0;
		virtual bool RemoveOccupants(cISC4OccupantFilter* pFilter, bool bShutOccupantsDown, uint32_t dwMsgData) = 0;
		virtual bool MoveOccupant(cISC4Occupant* pOccupant, bool bUnknown) = 0;
		virtual bool IsCellEmpty(int32_t nX, int32_t nZ) = 0;
		virtual int32_t GetBoundingCells(int nUnknown1, int nUnknown2, int* nUnknown3[2], int& nUnknown4) = 0;
		virtual bool FindOccupant(cISC4Occupant* pOccupant, bool bUnknown, int* nX, int* nZ) = 0;
		virtual bool GetFirstOccupantByPosition(cISC4Occupant*& ppOccupant, float fX, float fZ, uint32_t dwUnknown) = 0;
		virtual bool GetFirstOccupantByPosition(cISC4Occupant*& ppOccupant, float fX, float fZ, cISC4OccupantFilter* pFilter) = 0;
		virtual bool GetFirstOccupant(cISC4Occupant*& ppOccupant, int nX, int nZ, uint32_t dwUnknown) = 0;
		virtual bool GetFirstOccupant(cISC4Occupant*& ppOccupant, int nX, int nZ, cISC4OccupantFilter* pFilter) = 0;
		virtual bool GetFirstOccupantByStandardCityCell(cISC4Occupant*& ppOccupant, int nX, int nZ, uint32_t dwUnknown) = 0;
		virtual bool GetFirstOccupantByStandardCityCell(cISC4Occupant*& ppOccupant, int nX, int nZ, cISC4OccupantFilter* pFilter) = 0;
		virtual bool GetFirstOccupantByStandardCityCells(cISC4Occupant*& ppOccupant, int const* nXCells, int const* nZCells, uint32_t dwUnknown) = 0;
		virtual bool GetFirstOccupantByStandardCityCells(cISC4Occupant*& ppOccupant, int const* nXCells, int const* nZCells, cISC4OccupantFilter* pFilter) = 0;
		virtual bool GetOccupantsByBBox(SC4List<cISC4Occupant*>& sOccupants, float const* fXCells, float const* fZCells, uint32_t dwType, uint32_t dwUnknown) = 0;
		virtual bool GetOccupantsByBBox(SC4List<cISC4Occupant*>& sOccupants, float const* fXCells, float const* fZCells, cISC4OccupantFilter* pFilter, uint32_t dwUnknown) = 0;
		virtual bool GetOccupantsByOccupantManagerCells(SC4List<cISC4Occupant*>& sOccupants, int const* fXCells, int const* fZCells, uint32_t dwType, uint32_t dwUnknown) = 0;
		virtual bool GetOccupantsByOccupantManagerCells(SC4List<cISC4Occupant*>& sOccupants, int const* fXCells, int const* fZCells, cISC4OccupantFilter* pFilter, uint32_t dwUnknown) = 0;
		virtual bool GetOccupantsByStandardCityCells(SC4List<cISC4Occupant*>& sOccupants, int const* fXCells, int const* fZCells, uint32_t dwType, uint32_t dwUnknown) = 0;
		virtual bool GetOccupantsByStandardCityCells(SC4List<cISC4Occupant*>& sOccupants, int const* fXCells, int const* fZCells, cISC4OccupantFilter* pFilter, uint32_t dwUnknown) = 0;
		virtual bool IterateOccupantsByBBox(bool(*pfIterator)(cISC4Occupant*, void*), void* pData, float const* pfUnknown1, float const* pfUnknown2, uint32_t dwUnknown) = 0;
		virtual bool IterateOccupantsByBBox(bool(*pfIterator)(cISC4Occupant*, void*), void* pData, float const* pfUnknown1, float const* pfUnknown2, cISC4OccupantFilter* pFilter) = 0;
		virtual bool IterateOccupants(bool(*pfIterator)(cISC4Occupant*, void*), void* pData, int const* pnUnknown1, int const* pnUnknown2, uint32_t dwUnknown) = 0;
		virtual bool IterateOccupants(bool(*pfIterator)(cISC4Occupant*, void*), void* pData, int const* pnUnknown1, int const* pnUnknown2, cISC4OccupantFilter* pFilter) = 0;
		virtual bool IterateOccupantsByStandardCityCell(bool(*pfIterator)(cISC4Occupant*, void*), void* pData, int const* pnUnknown1, int const* pnUnknown2, uint32_t dwUnknown) = 0;
		virtual bool IterateOccupantsByStandardCityCell(bool(*pfIterator)(cISC4Occupant*, void*), void* pData, int const* pnUnknown1, int const* pnUnknown2, cISC4OccupantFilter* pFilter) = 0;
		virtual bool ReleaseOccupantList(SC4List<cISC4Occupant*>& sList) = 0;
};

class cISC4PropOccupant : public cIGZUnknown
{
public:
	class PropProfile
	{
		uint32_t occupantClassID;
		cS3DVector3 occupantSize;
		uint32_t requesterSatisfaction;
		uint8_t wealth;
		uint32_t crimeIncidentID;
	};
	typedef uint8_t tPropTimerMask;
	virtual cISC4Occupant* AsOccupant() = 0;
	virtual void SetBoundingBox(float const* unknown1, float const* unknown2) = 0;
	virtual cSC4PropPlacementProperties* GetPropPlacementProperties() = 0;
	virtual void SetPropPlacementProperties(cSC4PropPlacementProperties*) = 0;
	virtual uint32_t GetPropType() const = 0;
	virtual void SetPropType(uint32_t type) = 0;
	virtual int32_t GetOrientation() const = 0;
	virtual bool SetOrientation(int32_t unknown1) = 0;
	virtual void SetState(uint32_t unknown1) = 0;
	virtual uint8_t GetState() const = 0;
	virtual void SetTimeOfDayRange(float unknown1, float unknown2) = 0;
	virtual void GetTimeOfDayRange(float& unknown1, float& unknown2) const = 0;
	virtual void SetSimulatorDateRange(uint32_t unknown1, uint32_t unknown2, uint8_t unknown3, uint8_t unknown4) = 0;
	virtual void TickSimulatorDate(cIGZDate const& unknown1) = 0;
	virtual void SetRandomChance(uint8_t unknown1) = 0;
	virtual uint8_t GetRandomChance() const = 0;
	virtual uint8_t GetPropTimerBitfield() const = 0;
	virtual bool GetPropTimerState(tPropTimerMask mask) const = 0;
	virtual void SetPropTimerState(tPropTimerMask mask, bool unknown2) = 0;
	virtual uint8_t GetPropUsage() const = 0;
	virtual void SetPropUsage(uint8_t usage) = 0;
};

class cIGZBuffer : public cIGZUnknown
{
public:
	enum eLockFlags
	{
		IsDirtyUpdate = 0x8000,
	};
	virtual bool Init(uint32_t width, uint32_t height, cGZBufferColorType::eColorType bufferColorType, uint32_t colorDepthInBits) = 0;
	virtual bool Shutdown(void) = 0;
	virtual bool Uninitialize(void) = 0;
	virtual bool Lock(uint32_t lockFlags) = 0;
	virtual bool Unlock(uint32_t lockFlags) = 0;
	virtual bool IsLocked() const = 0;
	virtual int32_t Width() const = 0;
	virtual int32_t Height() const = 0;
	virtual cRZRect* GetBufferArea() const = 0;
	virtual void GetBufferArea(cRZRect& rect) const = 0;
	virtual uint32_t GetMemoryUsage() const = 0;
	virtual cGZBufferColorType GetColorType() const = 0;
	virtual void GetColorType(cGZBufferColorType& colorType) const = 0;
	virtual uint32_t GetBitsPerPixel() const = 0;
	virtual uint32_t GetBytesPerPixel() const = 0;
	virtual bool Fill(uint32_t color, cRZRect const& targetArea, cRZRect* outFilledArea) = 0;
	virtual bool Fill(uint32_t color, int32_t x, int32_t y, int32_t width, int32_t height, cRZRect* outFilledArea) = 0;
	virtual bool Fill(uint32_t color, cRZRect* outFilledArea) = 0;
	virtual uint32_t GetPixel(uint32_t x, uint32_t y) const = 0;
	virtual void SetPixel(uint32_t x, uint32_t y, uint32_t color) = 0;
	virtual void SetTransparency(uint32_t color) = 0;
	virtual uint32_t GetTransparency() const = 0;
	virtual bool IsPixelTransparent(uint32_t x, uint32_t y) = 0;
	virtual bool GetTransparentColor(uint32_t& color) const = 0;
	virtual void RemoveTransparency() = 0;
	virtual bool DrawLine(int32_t, int32_t, int32_t, int32_t, int32_t, uint32_t) = 0;
	virtual bool Blt(cIGZBuffer* srcBuffer, cRZRect const& srcRect, cRZRect const& targetRect, cRZRect const*) = 0;
	virtual uint32_t ConvertRGBValueToNative(uint8_t red, uint8_t green, uint8_t blue) = 0;
	virtual bool ConvertNativeValueToRGB(uint32_t color, uint8_t& red, uint8_t& green, uint8_t& blue) = 0;
	virtual uint32_t ConvertRGBAValueToNative(uint8_t red, uint8_t green, uint8_t blue, uint8_t alpha) = 0;
	virtual bool ConvertNativeValueToRGBA(uint32_t color, uint8_t& red, uint8_t& green, uint8_t& blue, uint8_t& alpha) = 0;
	virtual uint32_t GetColorSurfaceBits() = 0;
	virtual uint32_t GetColorSurfaceStride() = 0;
	virtual uint32_t GetChangeCounter() = 0;
	virtual cIGZBufferHardwareCache* GetHardwareCache() = 0;
	virtual bool SetHardwareCache(cIGZBufferHardwareCache* cache) = 0;
	virtual bool IsReady() = 0;
};

class cIGZMessage2 : public cIGZUnknown
{
	public:
		virtual bool Create(uint32_t dwTypeIID, void** ppUnknown) const = 0;
		virtual uint32_t GetType(void) const = 0;
		virtual uint32_t SetType(uint32_t dwType) = 0;
		virtual bool operator==(cIGZMessage2 const& msgOther) const = 0;
		virtual bool operator<(cIGZMessage2 const& msgOther) const = 0;
};

class cIGZMessage2Standard : public cIGZMessage2
{
	public:
		virtual bool GetHasData1(void) const = 0;
		virtual intptr_t GetData1(void) const = 0;
		virtual void* GetVoid1(void) const = 0;
		virtual cIGZMessage2Standard* SetData1(intptr_t ulData) = 0;
		virtual cIGZMessage2Standard* SetVoid1(void* pData) = 0;
		virtual bool GetHasData2(void) const = 0;
		virtual intptr_t GetData2(void) const = 0;
		virtual void* GetVoid2(void) const = 0;
		virtual cIGZMessage2Standard* SetData2(intptr_t ulData) = 0;
		virtual cIGZMessage2Standard* SetVoid2(void* pData) = 0;
		virtual bool GetHasData3(void) const = 0;
		virtual intptr_t GetData3(void) const = 0;
		virtual void* GetVoid3(void) const = 0;
		virtual cIGZMessage2Standard* SetData3(intptr_t ulData) = 0;
		virtual cIGZMessage2Standard* SetVoid3(void* pData) = 0;
		virtual bool GetHasData4(void) const = 0;
		virtual intptr_t GetData4(void) const = 0;
		virtual void* GetVoid4(void) const = 0;
		virtual cIGZMessage2Standard* SetData4(intptr_t ulData) = 0;
		virtual cIGZMessage2Standard* SetVoid4(void* pData) = 0;
		virtual bool GetHasString(void) const = 0;
		virtual bool GetString(uint32_t dwMaxLen, void** ppStringOut) const = 0;
		virtual cIGZMessage2Standard* SetString(cIGZString* pString) = 0;
		virtual bool GetHasIGZUnknown(void) const = 0;
		virtual cIGZUnknown* GetIGZUnknown(void) const = 0;
		virtual cIGZMessage2Standard* SetIGZUnknown(cIGZUnknown* pObj) = 0;
		virtual bool GetHasExtra(void) const = 0;
		virtual uint32_t GetExtra(uint32_t dwLen, void** ppOut) const = 0;
		virtual bool SetExtra(cIGZSerializable* pSerializable) = 0;
};

class cIGZMessageTarget2 : public cIGZUnknown
{
	public:
		virtual bool DoMessage(cIGZMessage2* pMessage) = 0;
};

class cIGZMessageServer2 : public cIGZUnknown
{
	public:
		virtual bool MessageSend(cIGZMessage2* pMessage) = 0;
		virtual bool MessagePost(cIGZMessage2* pMessage, bool bHighPriority) = 0;
		virtual bool AddNotification(cIGZMessageTarget2* pTarget, uint32_t dwMessageID) = 0;
		virtual bool RemoveNotification(cIGZMessageTarget2* pTarget, uint32_t dwMessageID) = 0;
		virtual bool GeneralMessagePostToTarget(cIGZMessage2* pMessage, cIGZMessageTarget2* pTarget) = 0;
		virtual bool CancelGeneralMessagePostsToTarget(cIGZMessageTarget2* pTarget) = 0;
		virtual bool OnTick(uint32_t unknown1) = 0;
		virtual uint32_t GetMessageQueueSize(void) = 0;
		virtual cIGZMessageServer2* SetAlwaysClearQueueOnTick(bool bToggle) = 0;
		virtual uint32_t GetRefCount(void) = 0;
		virtual cIGZMessage2* CreateMessage(uint32_t clsid, uint32_t msgid, void** ppData) = 0;
};

class cIGZCheatCodeManager : public cIGZUnknown
{
	public:
		virtual bool RegisterCheatCode(uint32_t clsid, cIGZString const& szCheatName) = 0;
		virtual bool UnregisterCheatCode(uint32_t clsid) = 0;
		virtual bool AddNotification(cIGZMessageTarget* pTarget, uint32_t dwMessageID) = 0;
		virtual bool RemoveNotification(cIGZMessageTarget* pTarget, uint32_t dwMessageID) = 0;
		virtual bool AddNotification2(cIGZMessageTarget2* pTarget, uint32_t dwMessageID) = 0;
		virtual bool RemoveNotification2(cIGZMessageTarget2* pTarget, uint32_t dwMessageID) = 0;
		virtual cIGZCheatCodeManager* EnableCheatCodeHistory(bool bEnable) = 0;
		virtual bool ClearCheatCodeHistory(void) = 0;
		virtual bool GetCheatCodeSaveData(void*, uint32_t& dwSize) = 0;
		virtual bool SetCheatCodeSaveData(void const*, uint32_t dwSize) = 0;
		virtual int32_t GetListOfAllCheatStrings(cIGZString** ppStringsOut, uint32_t& dwSize) = 0;
		virtual bool HasUserUsedCheat(uint32_t clsid) = 0;
		virtual bool GetCheatState(uint32_t clsid) = 0;
		virtual int32_t GetCheatsWithEnabledStates(uint32_t* pCLSIDsOut, uint32_t& dwCountOut) = 0;
		virtual bool SetCheatState(uint32_t clsid, bool bState) = 0;
		virtual bool SetStateShouldBeSaved(uint32_t clsid, bool bToggle) = 0;
		virtual bool ClearAllEnabledCheatStates(void) = 0;
		virtual bool SendCheatNotifications(cIGZString const& szCheatString, uint32_t dwCheatID) = 0;
		virtual bool DoesCheatCodeMatch(cIGZString const& szCheatName, uint32_t& dwCheatID) = 0;
		virtual bool DoDefaultCheatCodeProcessing(cIGZString const& szCheatLine, uint32_t& dwCheatID) = 0;
		virtual bool EnableCheatCodes(bool bEnable, cIGZString const& szCompressionKey) = 0;
		virtual bool GetCheatCodesEnabled(void) = 0;
		virtual bool GetCheatCodePassword(uint8_t* pszPassword, uint32_t& dwLen) = 0;
		virtual bool SetCheatCodePassword(uint8_t* pszPassword, uint32_t dwLen) = 0;
		virtual bool SetEnableDisableStrings(cIGZString const&, cIGZString const&) = 0;
};

class cIGZSystemService : public cIGZUnknown
{
	public:
		virtual uint32_t GetServiceID(void) = 0;
		virtual cIGZSystemService* SetServiceID(uint32_t dwServiceId) = 0;
		virtual int32_t GetServicePriority(void) = 0;
		virtual bool IsServiceRunning(void) = 0;
		virtual cIGZSystemService* SetServiceRunning(bool bRunning) = 0;
		virtual bool Init(void) = 0;
		virtual bool Shutdown(void) = 0;
		virtual bool OnTick(uint32_t unknown1) = 0;
		virtual bool OnIdle(uint32_t unknown1) = 0;
		virtual int32_t GetServiceTickPriority() = 0;
};

class cISC4Region : public cIGZUnknown
{
	public:
		enum class eCityTileSize : uint32_t
		{
			Small = 0,
			Medium = 1,
			Large = 2
		};
		class cLocation
		{
		public:
			uint32_t x;
			uint32_t z;
			eCityTileSize cityTileSize;
		};
		virtual SC4String* GetName(void) = 0;
		virtual bool SetName(const cIGZString& szName) = 0;
		virtual SC4String* GetDirectoryName(void) = 0;
		virtual bool SetDirectoryName(const cIGZString& szName) = 0;
		virtual bool LoadConfig(void) = 0;
		virtual bool Init(void) = 0;
		virtual bool Shutdown(void) = 0;
		virtual bool Delete(void) = 0;
		virtual cISC4RegionalCity** GetCity(uint32_t x, uint32_t y) = 0;
		virtual cISC4RegionalCity**& InsertCity(cISC4RegionalCity* pCity) = 0;
		virtual bool RemoveCity(cISC4RegionalCity*& pCity) = 0;
		virtual bool DeleteCity(cISC4RegionalCity*& pCity) = 0;
		virtual bool ReloadCity(cISC4RegionalCity*& pCity) = 0;
		virtual bool MoveCity(cISC4Region* pRegion, cISC4RegionalCity* pCity, int32_t x, int32_t y) = 0;
		virtual bool GetAllCities(SC4List<cISC4RegionalCity*>& pList) = 0;
		virtual int GetBaseTerrainType(void) = 0;
		virtual cISC4Region* SetBaseTerrainType(int nType) = 0;
		virtual int GetBaseTerrainHeight(void) = 0;
		virtual int32_t GetWaterPrefs(uint8_t& cUnknown1, uint8_t& cUnknown2) = 0;
		virtual bool ResetTutorialCity(uint32_t dwTutorialCityID) = 0;
		virtual bool GetCityLocations(SC4Vector<cLocation>& cityLocations) = 0;
		virtual int32_t GetBoundingRect(intptr_t pRectLongs) = 0;
};

class cISC4RegionalCity : public cIGZUnknown
{
	public:
		virtual bool Init(void) = 0;
		virtual bool Shutdown(void) = 0;
		virtual bool GetPosition(int32_t& nX, int32_t& nZ) const = 0;
		virtual bool SetPosition(int32_t nX, int32_t nZ, bool bDoRearrange) = 0;
		virtual bool GetCitySize(int32_t& nX, int32_t& nZ) const = 0;
		virtual bool SetCitySize(int32_t nX, int32_t nZ) = 0;
		virtual int32_t GetPopulation(void) const = 0;
		virtual int32_t GetCommercialJobs(void) const = 0;
		virtual int32_t GetIndustrialJobs(void) const = 0;
		virtual float GetWorkforcePercentage(void) const = 0;
		virtual int32_t GetMayorRating(void) const = 0;
		virtual int32_t GetDifficultyLevel(void) const = 0;
		virtual float GetTaxRate(uint32_t dwTaxType) const = 0;
		virtual int32_t GetPopulation(uint32_t dwPopulationType) const = 0;
		virtual int32_t GetExtrapolatedPopulation(uint32_t dwPopulationType) const = 0;
		virtual int32_t GetAllowableExtrapolation(uint32_t dwPopulationType) const = 0;
		virtual int32_t ExtrapolateGrowth(uint32_t dwPopulationType, float fAddedPop) = 0;
		virtual cISC4RegionalCity* FindConnection(int32_t nUnknown1, int32_t nUnknown2, int32_t nUnknown3) const = 0;
		virtual bool GetAllConnections(SC4List<cISC4NeighborConnection*>& sList) const = 0;
		virtual bool ChangeSymmetricConnection(cISC4NeighborConnection* pConnection, bool bUnknown) = 0;
		virtual bool SetupPreferences(SC4NewCityPreferences* pPreferences) = 0;
		virtual bool UpdateCityCache(SC4NewCityPreferences* pPreferences) = 0;
		virtual bool SetupCity(cISC4City* pCity) = 0;
		virtual bool UpdateCityCache(cISC4City* pCity) = 0;
		virtual uint32_t GetCitySerialNumber(void) const = 0;
		virtual bool SetCitySerialNumber(uint32_t dwSerialNumber) = 0;
		virtual bool GetOriginalLanguageAndCountry(int32_t& nLanguage, int32_t& nCountry) const = 0;
		virtual bool GetLastLanguageAndCountry(int32_t& nLanguage, int32_t& nCountry) = 0;
		virtual bool GetCitySaveFilePath(cIGZString& sPath) const = 0;
		virtual bool SetCitySaveFilePath(cIGZString const& sPath) = 0;
		virtual bool GetCityName(cIGZString& sName) const = 0;
		virtual bool SetCityName(cIGZString const& sName) = 0;
		virtual bool GetMayorName(cIGZString& sName) const = 0;
		virtual bool SetMayorName(cIGZString const& sName) = 0;
		virtual bool GetUtilityAdvisorName(cIGZString& sName) const = 0;
		virtual bool SetUtilityAdvisorName(cIGZString const& sName) = 0;
		virtual bool GetCityDescription(cIGZString& sDescription) const = 0;
		virtual bool SetCityDescription(cIGZString const& sDescription) = 0;
		virtual uint32_t GetBirthDate(void) const = 0;
		virtual bool SetBirthDate(uint32_t dwBirthDate) = 0;
		virtual bool GetEstablished(void) const = 0;
		virtual bool SetEstablished(bool bEstablished) = 0;
		virtual bool GetWorldPosition(float& fX, float& fZ) const = 0;
		virtual bool SetWorldPosition(float fX, float fZ) = 0;
		virtual float GetWorldBaseElevation(void) const = 0;
		virtual bool GetWorldBaseElevation(float fElevation) = 0;
		virtual int32_t GetWorldHemisphere(void) const = 0;
		virtual float GetBudget(void) const = 0;
		virtual bool SetBudget(float fBudget) = 0;
		virtual float GetIncome(void) const = 0;
		virtual bool SetIncome(float fIncome) = 0;
		virtual float GetExported(int32_t nCommodity) const = 0;
		virtual bool SetExported(int32_t nCommodity, float fExports) = 0;
		virtual float GetImported(int32_t nCommodity) const = 0;
		virtual bool SetImported(int32_t nCommodity, float fImports) = 0;
		virtual float GetProduced(int32_t nCommodity) const = 0;
		virtual bool SetProduced(int32_t nCommodity, float fProduced) = 0;
		virtual float GetDemanded(int32_t nCommodity) const = 0;
		virtual bool SetDemanded(int32_t nCommodity, float fDemanded) = 0;
		virtual float GetCostPerUnit(int32_t nCommodity) const = 0;
		virtual bool SetCostPerUnit(int32_t nCommodity, float fCostPerUnit) = 0;
		virtual float GetCommodityBalance(int32_t nCommodity) const = 0;
		virtual uint32_t GetTutorialGUID(void) const = 0;
		virtual bool SetTutorialGUID(uint32_t dwGUID) = 0;
		virtual bool IsTutorial(void) const = 0;
		virtual bool UpdateLocalDeals(void) = 0;
		virtual bool SetLocalDeals(SC4List<cISC4NeighborDeal*>& sList) = 0;
		virtual bool GetLocalDeals(SC4List<cISC4NeighborDeal*>& sList) = 0;
		virtual bool UpdateImportExport(void) = 0;
		virtual bool GetPointsOfInterest(uint32_t dwPointOfInterestType, SC4Vector<uint32_t>& sList) = 0;
};

class cISC4Simulator : public cIGZUnknown
{
	public:
		enum eAgentType : uint32_t
		{
			AgentTypeSimBegin = 0,
			AgentTypeSimEmergencyTime = 1,
			AgentTypeSimNewMinute = 2,
			AgentTypeSimNewHour = 3,
			AgentTypeSimNewDay = 4,
			AgentTypeSimNewWeek = 5,
			AgentTypeSimNewMonth = 6,
			AgentTypeSimNewYear = 7,
			AgentTypeSimSpecificDay = 8,
			AgentTypeSimSpecificTime = 9,
			AgentTypeSimIdle = 10,
		};
		enum eAgentFlags : uint32_t
		{
			AgentFlagNone = 0,
			AgentFlagEnabledForUnestablishedCities = 1,
			AgentFlagEnabledForEstablishedCities = 2
		};
		virtual bool Init(void) = 0;
		virtual bool Shutdown(void) = 0;
		virtual bool GetSimStartDate(cIGZDate& sDate) = 0;
		virtual cIGZDate* GetSimDate(void) = 0;
		virtual void GetSimDate(uint32_t* year, uint32_t* month, uint32_t* day, uint32_t* dayOfYear, uint32_t* weekDay) = 0;
		virtual int32_t GetSimDateNumber(void) = 0;
		virtual bool Pause(void) = 0;
		virtual bool HiddenPause(void) = 0;
		virtual bool EmergencyPause(void) = 0;
		virtual bool Resume(void) = 0;
		virtual bool HiddenResume(void) = 0;
		virtual bool EmergencyResume(void) = 0;
		virtual bool IsPaused(void) = 0;
		virtual bool IsHiddenPaused(void) = 0;
		virtual bool IsEmergencyPaused(void) = 0;
		virtual bool IsAnyPaused(void) = 0;
		virtual bool AddAgent(cIGZMessageTarget2* pAgent, eAgentType agentType, cIGZString const& szAgentName, eAgentFlags flags) = 0;
		virtual bool RemoveAgent(cIGZMessageTarget2* pAgent, eAgentType agentType) = 0;
		virtual bool RemoveAgent(cIGZMessageTarget2* pAgent) = 0;
		virtual bool RemoveAllAgents(void) = 0;
		virtual bool RemoveAllAgents(eAgentType agentType) = 0;
		virtual bool EnumerateAgentsByName(SC4Vector<SC4String>& sAgents) = 0;
		virtual bool GetAgentEnabled(cIGZString const& szAgentName) = 0;
		virtual bool SetAgentEnabled(cIGZString const& szAgentName, bool bEnabled) = 0;
		virtual int32_t GetSimSpeed(void) = 0;
		virtual bool SetSimSpeed(int32_t lSpeed) = 0;
		virtual int32_t GetSimTime(void) = 0;
		virtual bool SetSimTime(int32_t lTime) = 0;
		virtual bool SetMaxMillisecondsPerTick(uint32_t dwTime) = 0;
		virtual float GetAnimationTimeDilation(void) = 0;
		virtual bool SetCityEstablished(bool bEstablished) = 0;
};

class cIGZWinMessageFilter : public cIGZUnknown
{
public:
	virtual bool DoMessage(cIGZWin* pWin, cGZMessage& message) = 0;
};
