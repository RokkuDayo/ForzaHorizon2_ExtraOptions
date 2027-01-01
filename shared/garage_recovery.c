#include "shared/garage_recovery.h"
#include "shared/logging.h"
#include "shared/support.h"

// Check the same garage row FH2 is about to drive. Never rewrite its parts.
// Unused slots can be NULL, zero or -1.
#define PART(field, table) " AND (coalesce([" #field "],0)<=0 OR [" #field "] IN (SELECT Id FROM " #table "))"
static const char available[] =
    "CarId IN (SELECT Id FROM Data_Car)"
    PART(Engine, List_UpgradeEngine)
    PART(Drivetrain, List_UpgradeDrivetrain)
    PART(CarBody, List_UpgradeCarBody)
    PART(Motor, List_UpgradeMotor)
    PART(Brakes, List_UpgradeBrakes)
    PART(SpringDamper, List_UpgradeSpringDamper)
    PART(AntiSwayFront, List_UpgradeAntiSwayFront)
    PART(AntiSwayRear, List_UpgradeAntiSwayRear)
    PART(TireCompound, List_UpgradeTireCompound)
    PART(RearWing, List_UpgradeRearWing)
    PART(RimSizeFront, List_UpgradeRimSizeFront)
    PART(RimSizeRear, List_UpgradeRimSizeRear)
    PART(Camshaft, List_UpgradeEngineCamshaft)
    PART(Valves, List_UpgradeEngineValves)
    PART(Displacement, List_UpgradeEngineDisplacement)
    PART(PistonsCompression, List_UpgradeEnginePistonsCompression)
    PART(FuelSystem, List_UpgradeEngineFuelSystem)
    PART(Ignition, List_UpgradeEngineIgnition)
    PART(Exhaust, List_UpgradeEngineExhaust)
    PART(Intake, List_UpgradeEngineIntake)
    PART(Flywheel, List_UpgradeEngineFlywheel)
    PART(Manifold, List_UpgradeEngineManifold)
    PART(RestrictorPlate, List_UpgradeEngineRestrictorPlate)
    PART(OilCooling, List_UpgradeEngineOilCooling)
    PART(SingleTurbo, List_UpgradeEngineTurboSingle)
    PART(TwinTurbo, List_UpgradeEngineTurboTwin)
    PART(QuadTurbo, List_UpgradeEngineTurboQuad)
    PART(SuperchargerCSC, List_UpgradeEngineCSC)
    PART(SuperchargerDSC, List_UpgradeEngineDSC)
    PART(Intercooler, List_UpgradeEngineIntercooler)
    PART(Clutch, List_UpgradeDrivetrainClutch)
    PART(Transmission, List_UpgradeDrivetrainTransmission)
    PART(Driveline, List_UpgradeDrivetrainDriveline)
    PART(Differential, List_UpgradeDrivetrainDifferential)
    PART(FrontBumper, List_UpgradeCarBodyFrontBumper)
    PART(RearBumper, List_UpgradeCarBodyRearBumper)
    PART(Hood, List_UpgradeCarBodyHood)
    PART(SideSkirts, List_UpgradeCarBodySideSkirt)
    PART(TireWidthFront, List_UpgradeCarBodyTireWidthFront)
    PART(TireWidthRear, List_UpgradeCarBodyTireWidthRear)
    PART(WeightReduction, List_UpgradeCarBodyWeight)
    PART(ChassisStiffness, List_UpgradeCarBodyChassisStiffness)
    PART(MotorParts, List_UpgradeMotorParts)
    PART(WheelStyle, List_Wheels);
#undef PART

typedef void *(*Query)(void *, void *, const char *);

// The game's formatter has a 256-byte buffer. Extend the query only at
// dispatch, after the profile table name and garage ID have been formatted.
static void *garage_query(void *db, void *out, const char *sql, unsigned slot) {
    Query execute = (Query)(*(void ***)db)[slot / sizeof(void *)];
    const size_t size = text_length(sql);
    const char *where = text_find(sql, size, " WHERE ");
    const char *limit = text_find(sql, size, " LIMIT 1");
    if (!where || size >= 256) return execute(db, out, sql);

    static const char order[] = " ORDER BY PartsValue,Id LIMIT 1";
    char *query = HeapAlloc(GetProcessHeap(), 0, sizeof(available) + 384);
    if (!query) return execute(db, out, sql);
    size_t prefix = limit ? (size_t)(where - sql) + 7 : size;
    memory_copy(query, sql, prefix);
    if (!limit) {
        memory_copy(query + prefix, " AND ", 5);
        prefix += 5;
    }
    memory_copy(query + prefix, available, sizeof(available));
    if (limit) {
        // Only reached when the current car failed the game's startup check.
        static const char purchased[] = " AND IsCarInstalledAndPurchased(CarId)";
        size_t end = prefix + sizeof(available) - 1;
        memory_copy(query + end, purchased, sizeof(purchased) - 1);
        memory_copy(query + end + sizeof(purchased) - 1, order, sizeof(order));
        log_append("GARAGE: current car unavailable. Selecting replacement.\r\n");
    }
    void *result = execute(db, out, query);
    HeapFree(GetProcessHeap(), 0, query);
    return result;
}



static void *horizon(void *db, void *out, const char *sql) { return garage_query(db, out, sql, 0x40); }
static void *fm5(void *db, void *out, const char *sql) { return garage_query(db, out, sql, 0x30); }
static void *fm6(void *db, void *out, const char *sql) { return garage_query(db, out, sql, 0x38); }

void garage_thunk(unsigned char *code, unsigned slot) {
    const unsigned char stub[] = {0x48,0xb8,0,0,0,0,0,0,0,0,0xff,0xe0};
    uintptr_t fn = (uintptr_t)(slot == 0x30 ? fm5 : slot == 0x38 ? fm6 : horizon);
    memory_copy(code, stub, sizeof(stub));
    memory_copy(code + 2, &fn, 8);
}

// Keep both LEAs for the native output handle and formatted SQL buffer.
// FM6 stores the SQL on RSP, the earlier games use RBP.
int garage_call(GarageCall *call, unsigned slot, unsigned output, intptr_t distance) {
    unsigned n = slot == 0x38 ? 12 : 11;
    call->size = n + 6;
    unsigned char *original = call->original;
    memory_copy(original, "\x48\x8b\x01", 3);
    memory_copy(original + 3, slot == 0x38 ? "\x4c\x8d\x44\x24\x50" : "\x4c\x8d\x45\xb0", n - 7);
    memory_copy(original + n - 4, "\x48\x8d\x95", 3);
    memory_copy(original + n - 1, &output, 4);
    original[n + 3] = 0xff;
    original[n + 4] = 0x50;
    original[n + 5] = (unsigned char)slot;
    intptr_t delta = distance - n - 5;
    if (delta != (int32_t)delta) return 0;
    memory_copy(call->code, original + 3, n);
    call->code[n] = 0xe8;
    memory_copy(call->code + n + 1, &delta, 4);
    call->code[n + 5] = 0x90;
    return 1;
}
