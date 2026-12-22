#include "Migration/RunCheckpoint.h"

#include "DungeonCheckpoint.h"
#include "Engine/World.h"
#include "Misc/Compression.h"
#include "Misc/Crc.h"
#include "PSGameState/ProjectSneakGameStateBase.h"
#include "Recovery/ArtifactRecovery.h"
#include "Serialization/MemoryReader.h"
#include "Serialization/MemoryWriter.h"
#include "Serialization/ObjectAndNameAsStringProxyArchive.h"

namespace
{
    namespace RunCheckpointWire
    {
        constexpr uint32 Format = 0x4D4B0003;
    }
    constexpr int32 MaxFrame = 32 * 1024;
    constexpr int32 MaxRaw = 256 * 1024;
    constexpr int32 CheckpointHeaderSize = 3 * sizeof(uint32);

    bool Pack(const TArray<uint8>& Raw, TArray<uint8>& Out)
    {
        int32 Size = Raw.Num();
        if (Size <= 0 || Size > MaxRaw)
        {
            return false;
        }
        TArray<uint8> Frame;
        FMemoryWriter Writer(Frame);
        uint32 Version = RunCheckpointWire::Format;
        uint32 Checksum = FCrc::MemCrc32(Raw.GetData(), Size);
        Writer << Version << Size << Checksum;
        int32 Capacity = FCompression::CompressMemoryBound(NAME_Zlib, Size);
        Frame.AddUninitialized(Capacity);
        if (!FCompression::CompressMemory(NAME_Zlib, Frame.GetData() + CheckpointHeaderSize,
            Capacity, Raw.GetData(), Size) || Capacity + CheckpointHeaderSize > MaxFrame)
        {
            return false;
        }
        Frame.SetNum(CheckpointHeaderSize + Capacity);
        Out = MoveTemp(Frame);
        return true;
    }

    bool Unpack(const TArray<uint8>& Frame, TArray<uint8>& Raw)
    {
        if (Frame.Num() <= CheckpointHeaderSize || Frame.Num() > MaxFrame)
        {
            return false;
        }
        FMemoryReader Reader(Frame);
        uint32 Version = 0, Checksum = 0;
        int32 Size = 0;
        Reader << Version << Size << Checksum;
        if (Version != RunCheckpointWire::Format || Size <= 0 || Size > MaxRaw)
        {
            return false;
        }
        Raw.SetNumUninitialized(Size);
        return FCompression::UncompressMemory(NAME_Zlib, Raw.GetData(), Size,
            Frame.GetData() + CheckpointHeaderSize, Frame.Num() - CheckpointHeaderSize)
            && FCrc::MemCrc32(Raw.GetData(), Size) == Checksum;
    }
}

bool RunCheckpoint::Capture(UWorld* World, TArray<uint8>& Out)
{
    auto* State = World ? World->GetGameState<AProjectSneakGameStateBase>() : nullptr;
    FDungeonCheckpoint Floor;
    if (!State || !State->HasAuthority() || State->IsRunRewardFinalized()
        || !FDungeonCheckpoint::Capture(*State, Floor))
    {
        return false;
    }
    TArray<uint8> Raw;
    FMemoryWriter Writer(Raw);
    FObjectAndNameAsStringProxyArchive Ar(Writer, false);
    Ar.ArNoDelta = true;
    uint8 Artifact = UArtifactRecovery::Capture(World);
    Ar << Artifact;
    FDungeonCheckpoint::StaticStruct()->SerializeItem(Ar, &Floor, nullptr);
    State->SerializeRunRoster(Ar);
    return !Ar.IsError() && Pack(Raw, Out);
}

bool RunCheckpoint::Restore(UWorld* World, const TArray<uint8>& Checkpoint)
{
    auto* State = World ? World->GetGameState<AProjectSneakGameStateBase>() : nullptr;
    TArray<uint8> Raw;
    if (!State || !State->HasAuthority() || State->IsRunRewardFinalized() || !Unpack(Checkpoint, Raw))
    {
        return false;
    }
    FMemoryReader Reader(Raw);
    Reader.ArMaxSerializeSize = MaxRaw;
    FObjectAndNameAsStringProxyArchive Ar(Reader, false);
    Ar.ArMaxSerializeSize = MaxRaw;
    uint8 Artifact = 0;
    Ar << Artifact;
    FDungeonCheckpoint Floor;
    FDungeonCheckpoint::StaticStruct()->SerializeItem(Ar, &Floor, nullptr);
    if (Ar.IsError() || Artifact > 3 || !FDungeonCheckpoint::Restore(*State, Floor))
    {
        return false;
    }
    State->SerializeRunRoster(Ar);
    if (Ar.IsError() || Reader.Tell() != Raw.Num())
    {
        return false;
    }
    UArtifactRecovery::Restore(World, Artifact, Floor.HighestVisitedFloor);
    return true;
}

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMigrationFrameTest, "MulliganKeep.Multiplayer.Migration.Frame",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::ProductFilter)
bool FMigrationFrameTest::RunTest(const FString&)
{
    TArray<uint8> Raw, Frame, Decoded;
    Raw.Init(37, 24000);
    if (!TestTrue(TEXT("Checkpoint fits"), Pack(Raw, Frame))) return false;
    TestTrue(TEXT("Checkpoint round-trip"), Unpack(Frame, Decoded) && Raw == Decoded);
    const TArray<uint8> Good = Frame;
    Raw.SetNum(MaxRaw + 1);
    TestTrue(TEXT("Oversize preserves previous checkpoint"), !Pack(Raw, Frame) && Frame == Good);
    Frame[8] ^= 1;
    TestFalse(TEXT("Wrong checksum rejected"), Unpack(Frame, Decoded));
    Frame = Good;
    Frame[0] ^= 1;
    TestFalse(TEXT("Wrong version rejected"), Unpack(Frame, Decoded));
    Frame.Reset();
    TestFalse(TEXT("Missing frame rejected"), Unpack(Frame, Decoded));
    return true;
}
#endif
