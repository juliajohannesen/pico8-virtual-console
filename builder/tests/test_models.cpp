#include "ArtifactExporter.hpp"
#include "BuildProfile.hpp"
#include "InputValidator.hpp"
#include "ProfileStore.hpp"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTemporaryDir>
#include <QtTest>

#if defined(Q_OS_UNIX)
#include <unistd.h>
#endif

using namespace p8vc;

namespace {

bool writeBytes(const QString& path, const QByteArray& bytes)
{
    const QFileInfo info(path);
    if (!QDir().mkpath(info.absolutePath()))
        return false;
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate))
        return false;
    return file.write(bytes) == bytes.size();
}

QByteArray readBytes(const QString& path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return QByteArray();
    return file.readAll();
}

QString createRepo(const QString& root)
{
    QDir().mkpath(root);
    writeBytes(root + QStringLiteral("/carts/starfall.p8"),
               QByteArray("__lua__\nprint(\"hello\")\n"));
    return root;
}

void makeBclim(const QString& path, int size, const QByteArray& magic = QByteArrayLiteral("CLIM"),
               int dimX = -1, int dimY = -1, int format = 2)
{
    QByteArray bytes(size * size, '\0');
    QByteArray footer(40, '\0');
    footer.replace(0, 4, magic);
    footer[28] = static_cast<char>(dimX < 0 ? size : dimX);
    footer[30] = static_cast<char>(dimY < 0 ? size : dimY);
    footer[32] = static_cast<char>(format);
    bytes.append(footer);
    writeBytes(path, bytes);
}

void writePcm(const QString& path, qint64 size)
{
    writeBytes(path, QByteArray(static_cast<int>(size), '\0'));
}

QByteArray pngHeader(int width, int height)
{
    QByteArray bytes = QByteArray::fromHex("89504e470d0a1a0a0000000d49484452");
    QByteArray dimensions(8, '\0');
    const auto putBigEndian = [&dimensions](int offset, int value) {
        dimensions[offset] = static_cast<char>((value >> 24) & 0xff);
        dimensions[offset + 1] = static_cast<char>((value >> 16) & 0xff);
        dimensions[offset + 2] = static_cast<char>((value >> 8) & 0xff);
        dimensions[offset + 3] = static_cast<char>(value & 0xff);
    };
    putBigEndian(0, width);
    putBigEndian(4, height);
    bytes.append(dimensions);
    bytes.append(QByteArray::fromHex("0806000000"));
    return bytes;
}

bool makeIconImage(const QString& path, int width, int height)
{
    QDir().mkpath(QFileInfo(path).absolutePath());
    QImage image(width, height, QImage::Format_ARGB32);
    image.fill(qRgba(220, 40, 60, 255));
    return image.save(path, "PNG");
}

void writeFakeMesonTree(const QString& dir, const QString& sourceRoot,
                        const QString& projectName = QStringLiteral("pico8-virtual-console"),
                        bool includeMesonInfoJson = true,
                        const QString& sourceOverride = QString())
{
    const QByteArray ninja = QStringLiteral("rule REGENERATE_BUILD\n command = /usr/bin/meson --internal regenerate %1 .\n")
                                 .arg(sourceRoot)
                                 .toUtf8();
    writeBytes(dir + QStringLiteral("/build.ninja"), ninja);
    const QByteArray projectInfo = QStringLiteral("{\"descriptive_name\":\"%1\"}").arg(projectName).toUtf8();
    writeBytes(dir + QStringLiteral("/meson-info/intro-projectinfo.json"), projectInfo);
    if (includeMesonInfoJson) {
        const QString source = sourceOverride.isEmpty() ? sourceRoot : sourceOverride;
        const QByteArray info = QStringLiteral("{\"directories\":{\"source\":\"%1\",\"build\":\"%2\"}}")
                                    .arg(source, dir)
                                    .toUtf8();
        writeBytes(dir + QStringLiteral("/meson-info/meson-info.json"), info);
    }
}

bool hasFieldMessage(const ValidationResult& result, const QString& field,
                     CheckSeverity severity = CheckSeverity::Error)
{
    for (const ValidationMessage& message : result.messages) {
        if (message.field == field && message.severity == severity)
            return true;
    }
    return false;
}

BuildProfile validGameProfile(const QString& repoRoot, const QString& id = QStringLiteral("profile-1"))
{
    BuildProfile profile = BuildProfile::create(PackageMode::SelectedCart, id);
    profile.name = QStringLiteral("Valid Game");
    profile.uniqueId = QStringLiteral("0xF8C70");
    profile.outputDir = repoRoot + QStringLiteral("/out");
    profile.buildDir.clear();
    return profile;
}

QStringList hiddenTempEntries(const QString& dirPath)
{
    QDir dir(dirPath);
    const QStringList entries = dir.entryList(QDir::Files | QDir::Hidden | QDir::System, QDir::Name);
    QStringList leftovers;
    for (const QString& entry : entries) {
        if (entry.startsWith(QLatin1String(".p8vc-")))
            leftovers.append(entry);
    }
    return leftovers;
}

} // namespace

class TestModels : public QObject {
    Q_OBJECT

private slots:
    void profileDefaults();
    void profileSerializationAndMigration();
    void uniqueIdAndProductCodeHelpers();
    void metadataFieldValidation();
    void uniqueIdValidationAndCollisions();
    void cartridgeValidation();
    void menuIconsAndAudioValidation();
    void customIconAndDirectoryValidation();
    void profileStoreRoundTripAndRelativePaths();
    void profileStoreWeirdPathsAndRecents();
    void profileStoreLoadAllRemoveAndUniqueId();
    void artifactExporterSuggestedNames();
    void artifactExporterSuccessAndOverwrite();
    void artifactExporterPreservationAndFailure();
};

void TestModels::profileDefaults()
{
    BuildProfile game = BuildProfile::create(PackageMode::SelectedCart, QStringLiteral("profile-1"));
    QCOMPARE(game.schemaVersion, 1);
    QCOMPARE(game.id, QStringLiteral("profile-1"));
    QCOMPARE(game.mode, PackageMode::SelectedCart);
    QCOMPARE(game.name, QStringLiteral("New Game"));
    QCOMPARE(game.cartPath, QStringLiteral("carts/starfall.p8"));
    QCOMPARE(game.displayTitle, QStringLiteral("P8VC Game"));
    QCOMPARE(game.publisher, QStringLiteral("P8VC"));
    QCOMPARE(game.internalTitle, QStringLiteral("P8VCGame"));
    QCOMPARE(game.productCode, QStringLiteral("P8VG"));
    QCOMPARE(game.uniqueId, QStringLiteral("0xF8C73"));
    QCOMPARE(game.fullTitleId(), QStringLiteral("000400000F8C7300"));
    QCOMPARE(game.buildCia, true);
    QCOMPARE(game.build3dsx, false);
    QVERIFY(game.customIconPath.isEmpty());
    QVERIFY(game.menuIconsDir.isEmpty());
    QVERIFY(game.menuAudioDir.isEmpty());
    QVERIFY(game.outputDir.isEmpty());
    QVERIFY(game.buildDir.isEmpty());
    QVERIFY(game.createdAt.isEmpty());
    QVERIFY(game.updatedAt.isEmpty());

    BuildProfile generatedA = BuildProfile::create(PackageMode::SelectedCart);
    BuildProfile generatedB = BuildProfile::create(PackageMode::SelectedCart);
    QVERIFY(!generatedA.id.isEmpty());
    QVERIFY(!generatedB.id.isEmpty());
    QVERIFY(generatedA.id != generatedB.id);

    BuildProfile runtime = BuildProfile::createStarfall(QStringLiteral("runtime-1"));
    QCOMPARE(runtime.mode, PackageMode::StarfallRuntime);
    QCOMPARE(runtime.displayTitle, QStringLiteral("P8VC Starfall"));
    QCOMPARE(runtime.publisher, QStringLiteral("P8VC"));
    QCOMPARE(runtime.internalTitle, QStringLiteral("P8VCRun"));
    QCOMPARE(runtime.productCode, QStringLiteral("P8VR"));
    QCOMPARE(runtime.uniqueId, QStringLiteral("0xF8C72"));
    QCOMPARE(runtime.fullTitleId(), QStringLiteral("000400000F8C7200"));
    QCOMPARE(runtime.cartPath, QStringLiteral("carts/starfall.p8"));

    game.displayTitle = QStringLiteral("Custom");
    game.internalTitle = QStringLiteral("CustomInternal");
    game.productCode = QStringLiteral("ABCD");
    game.uniqueId = QStringLiteral("0x12345");
    game.mode = PackageMode::StarfallRuntime;
    game.applyModeDefaults();
    QCOMPARE(game.displayTitle, QStringLiteral("P8VC Starfall"));
    QCOMPARE(game.internalTitle, QStringLiteral("P8VCRun"));
    QCOMPARE(game.productCode, QStringLiteral("P8VR"));
    QCOMPARE(game.uniqueId, QStringLiteral("0xF8C72"));
    game.mode = PackageMode::SelectedCart;
    game.applyModeDefaults();
    QCOMPARE(game.displayTitle, QStringLiteral("P8VC Game"));
    QCOMPARE(game.internalTitle, QStringLiteral("P8VCGame"));
    QCOMPARE(game.productCode, QStringLiteral("P8VG"));
    QCOMPARE(game.uniqueId, QStringLiteral("0xF8C73"));

    QCOMPARE(packageModeToString(PackageMode::SelectedCart), QStringLiteral("cart"));
    QCOMPARE(packageModeToString(PackageMode::StarfallRuntime), QStringLiteral("starfall"));
    QVERIFY(packageModeFromString(QStringLiteral("cart")) == PackageMode::SelectedCart);
    QVERIFY(packageModeFromString(QStringLiteral("starfall")) == PackageMode::StarfallRuntime);
    QVERIFY(!packageModeFromString(QStringLiteral("bogus")).has_value());

    QCOMPARE(BuildProfile::suggestDisplayTitle(QStringLiteral("carts/starfall.p8")), QStringLiteral("Starfall"));
    QCOMPARE(BuildProfile::suggestDisplayTitle(QStringLiteral("carts/celeste.p8")), QStringLiteral("Celeste"));
    QCOMPARE(BuildProfile::suggestDisplayTitle(QStringLiteral("/tmp/my_cool-game.p8")), QStringLiteral("My Cool Game"));
    QCOMPARE(BuildProfile::suggestDisplayTitle(QStringLiteral("myGame.p8")), QStringLiteral("My Game"));
    QCOMPARE(BuildProfile::suggestDisplayTitle(QStringLiteral("data.p8.png")), QStringLiteral("Data"));
    QCOMPARE(BuildProfile::suggestDisplayTitle(QStringLiteral("foo.p8.png")), QStringLiteral("Foo"));
    QCOMPARE(BuildProfile::suggestDisplayTitle(QStringLiteral("foo.png")), QStringLiteral("Foo"));
    QCOMPARE(BuildProfile::suggestDisplayTitle(QStringLiteral("my_game.P8.PNG")), QStringLiteral("My Game"));
    QCOMPARE(BuildProfile::suggestDisplayTitle(QStringLiteral("my_game.PNG")), QStringLiteral("My Game"));
    QVERIFY(BuildProfile::suggestDisplayTitle(QString()).isEmpty());

    BuildProfile copy = runtime;
    QVERIFY(copy == runtime);
    copy.name = QStringLiteral("Other");
    QVERIFY(copy != runtime);
}

void TestModels::profileSerializationAndMigration()
{
    BuildProfile profile = BuildProfile::create(PackageMode::SelectedCart, QStringLiteral("profile-1"));
    profile.name = QStringLiteral("Celeste 星");
    profile.cartPath = QStringLiteral("carts/my game.p8");
    profile.displayTitle = QStringLiteral("Celeste — 星の冒険");
    profile.publisher = QStringLiteral("P8VC");
    profile.internalTitle = QStringLiteral("Celeste_1");
    profile.productCode = QStringLiteral("CTR-H-P8VG");
    profile.uniqueId = QStringLiteral("0xf8c73");
    profile.customIconPath = QStringLiteral("assets/icon.png");
    profile.menuIconsDir = QStringLiteral("assets/icons");
    profile.menuAudioDir = QStringLiteral("assets/audio");
    profile.outputDir = QStringLiteral("/tmp/out dir");
    profile.buildDir = QStringLiteral("build/custom");
    profile.buildCia = false;
    profile.build3dsx = true;
    profile.createdAt = QStringLiteral("2025-01-02T03:04:05.000Z");
    profile.updatedAt = QStringLiteral("2025-01-02T03:04:06.000Z");

    const QJsonObject json = profile.toJson();
    QCOMPARE(json.value(QStringLiteral("schemaVersion")).toInt(), 1);
    QCOMPARE(json.value(QStringLiteral("mode")).toString(), QStringLiteral("cart"));
    QCOMPARE(json.value(QStringLiteral("build3dsx")).toBool(), true);

    QString error = QStringLiteral("stale");
    auto restored = BuildProfile::fromJson(json, &error);
    QVERIFY(restored.has_value());
    QVERIFY(error.isEmpty());
    QVERIFY(*restored == profile);

    BuildProfile runtime = BuildProfile::createStarfall(QStringLiteral("runtime-1"));
    runtime.createdAt = QStringLiteral("2025-01-01T00:00:00.000Z");
    runtime.updatedAt = QStringLiteral("2025-01-01T00:00:01.000Z");
    const QJsonObject runtimeJson = runtime.toJson();
    QCOMPARE(runtimeJson.value(QStringLiteral("mode")).toString(), QStringLiteral("starfall"));
    auto restoredRuntime = BuildProfile::fromJson(runtimeJson);
    QVERIFY(restoredRuntime.has_value());
    QVERIFY(*restoredRuntime == runtime);

    // Invalid types and versions are rejected.
    {
        QJsonObject bad = json;
        bad.insert(QStringLiteral("schemaVersion"), QStringLiteral("1"));
        QString err;
        QVERIFY(!BuildProfile::fromJson(bad, &err).has_value());
        QVERIFY(!err.isEmpty());
    }
    {
        QJsonObject bad = json;
        bad.insert(QStringLiteral("mode"), 42);
        QVERIFY(!BuildProfile::fromJson(bad).has_value());
    }
    {
        QJsonObject bad = json;
        bad.insert(QStringLiteral("mode"), QStringLiteral("bogus"));
        QVERIFY(!BuildProfile::fromJson(bad).has_value());
    }
    {
        QJsonObject bad = json;
        bad.insert(QStringLiteral("buildCia"), QStringLiteral("yes"));
        QVERIFY(!BuildProfile::fromJson(bad).has_value());
    }
    {
        QJsonObject bad = json;
        bad.insert(QStringLiteral("displayTitle"), 123);
        QVERIFY(!BuildProfile::fromJson(bad).has_value());
    }
    {
        QJsonObject bad = json;
        bad.insert(QStringLiteral("schemaVersion"), 2);
        QString err;
        QVERIFY(!BuildProfile::fromJson(bad, &err).has_value());
        QVERIFY(!err.isEmpty());
    }
    {
        QJsonObject bad = json;
        bad.insert(QStringLiteral("schemaVersion"), 1.5);
        QVERIFY(!BuildProfile::fromJson(bad).has_value());
    }

    // Missing schemaVersion / schemaVersion 0 migrates with mode defaults.
    {
        QJsonObject legacy;
        legacy.insert(QStringLiteral("mode"), QStringLiteral("starfall"));
        legacy.insert(QStringLiteral("displayTitle"), QStringLiteral("Old Title"));
        legacy.insert(QStringLiteral("build3dsx"), true);
        QString err;
        auto migrated = BuildProfile::fromJson(legacy, &err);
        QVERIFY(migrated.has_value());
        QVERIFY(err.isEmpty());
        QCOMPARE(migrated->schemaVersion, 1);
        QCOMPARE(migrated->mode, PackageMode::StarfallRuntime);
        QCOMPARE(migrated->displayTitle, QStringLiteral("Old Title"));
        QCOMPARE(migrated->publisher, QStringLiteral("P8VC"));
        QCOMPARE(migrated->internalTitle, QStringLiteral("P8VCRun"));
        QCOMPARE(migrated->productCode, QStringLiteral("P8VR"));
        QCOMPARE(migrated->uniqueId, QStringLiteral("0xF8C72"));
        QCOMPARE(migrated->cartPath, QStringLiteral("carts/starfall.p8"));
        QCOMPARE(migrated->buildCia, true);
        QCOMPARE(migrated->build3dsx, true);
        QVERIFY(migrated->menuIconsDir.isEmpty());
    }
    {
        QJsonObject legacy;
        legacy.insert(QStringLiteral("schemaVersion"), 0);
        auto migrated = BuildProfile::fromJson(legacy);
        QVERIFY(migrated.has_value());
        QCOMPARE(migrated->schemaVersion, 1);
        QCOMPARE(migrated->mode, PackageMode::SelectedCart);
        QCOMPARE(migrated->displayTitle, QStringLiteral("P8VC Game"));
        QCOMPARE(migrated->internalTitle, QStringLiteral("P8VCGame"));
        QCOMPARE(migrated->productCode, QStringLiteral("P8VG"));
        QCOMPARE(migrated->uniqueId, QStringLiteral("0xF8C73"));
        QCOMPARE(migrated->name, QStringLiteral("New Game"));
    }
    // Explicit empty values are preserved rather than replaced by defaults.
    {
        QJsonObject explicitEmpty;
        explicitEmpty.insert(QStringLiteral("mode"), QStringLiteral("cart"));
        explicitEmpty.insert(QStringLiteral("cartPath"), QStringLiteral(""));
        explicitEmpty.insert(QStringLiteral("displayTitle"), QStringLiteral(""));
        auto loaded = BuildProfile::fromJson(explicitEmpty);
        QVERIFY(loaded.has_value());
        QVERIFY(loaded->cartPath.isEmpty());
        QVERIFY(loaded->displayTitle.isEmpty());
    }
}

void TestModels::uniqueIdAndProductCodeHelpers()
{
    const auto verifyNormalized = [](const QString& input, const QString& expected) {
        bool ok = false;
        const QString result = BuildProfile::normalizeUniqueId(input, &ok);
        QVERIFY2(ok, qPrintable(input));
        QCOMPARE(result, expected);
    };
    verifyNormalized(QStringLiteral("0xf8c73"), QStringLiteral("0xF8C73"));
    verifyNormalized(QStringLiteral("F8C73"), QStringLiteral("0xF8C73"));
    verifyNormalized(QStringLiteral("  0xF8c73  "), QStringLiteral("0xF8C73"));
    verifyNormalized(QStringLiteral("000f8c73"), QStringLiteral("0xF8C73"));
    verifyNormalized(QStringLiteral("000400000F8C7300"), QStringLiteral("0xF8C73"));
    verifyNormalized(QStringLiteral("0x000400000F8C7300"), QStringLiteral("0xF8C73"));
    verifyNormalized(QStringLiteral("0000000000F8C73"), QStringLiteral("0xF8C73"));
    verifyNormalized(QStringLiteral("0"), QStringLiteral("0x00000"));
    verifyNormalized(QStringLiteral("FFFFF"), QStringLiteral("0xFFFFF"));
    const QStringList invalidIds = {
        QString(), QStringLiteral("0x"), QStringLiteral("xyz"), QStringLiteral("0x100000"),
        QStringLiteral("100000"), QStringLiteral("0xF8C7G"), QStringLiteral("000400000F8C7201"),
        QStringLiteral("000400010F8C7300"), QStringLiteral("0xFFFFFFFFFFFFFFFF"),
    };
    for (const QString& input : invalidIds) {
        bool ok = true;
        BuildProfile::normalizeUniqueId(input, &ok);
        QVERIFY2(!ok, qPrintable(input));
    }

    bool ok = false;
    QCOMPARE(BuildProfile::parseUniqueId(QStringLiteral("0xf8c73"), &ok), 0xF8C73u);
    QVERIFY(ok);
    QCOMPARE(BuildProfile::parseUniqueId(QStringLiteral("0x00000"), &ok), 0u);
    QVERIFY(ok);
    QCOMPARE(BuildProfile::parseUniqueId(QStringLiteral("zzz"), &ok), 0u);
    QVERIFY(!ok);

    QCOMPARE(BuildProfile::formatFullTitleId(0xF8C73), QStringLiteral("000400000F8C7300"));
    QCOMPARE(BuildProfile::formatFullTitleId(0xF8C72), QStringLiteral("000400000F8C7200"));
    QCOMPARE(BuildProfile::formatFullTitleId(0), QStringLiteral("0004000000000000"));
    QCOMPARE(BuildProfile::formatFullTitleId(0xFFFFF), QStringLiteral("000400000FFFFF00"));
    QCOMPARE(InputValidator::canonicalUniqueId(0xF8C73), QStringLiteral("0xF8C73"));

    BuildProfile invalidProfile;
    invalidProfile.uniqueId = QStringLiteral("not-hex");
    QVERIFY(invalidProfile.fullTitleId().isEmpty());

    QString reason;
    QVERIFY(BuildProfile::isReservedUniqueId(0xF8C71, &reason));
    QVERIFY(reason.contains(QStringLiteral("F8C71")));
    QVERIFY(BuildProfile::isReservedUniqueId(0xF8C72, &reason));
    QVERIFY(reason.contains(QStringLiteral("F8C72")));
    QVERIFY(!BuildProfile::isReservedUniqueId(0xF8C73, &reason));
    QVERIFY(reason.isEmpty());
    QVERIFY(!BuildProfile::isReservedUniqueId(0x0, &reason));

    QCOMPARE(InputValidator::stripProductCodePrefix(QStringLiteral("ctr-h-p8vg")), QStringLiteral("p8vg"));
    QCOMPARE(InputValidator::stripProductCodePrefix(QStringLiteral("CTR-H-P8VG")), QStringLiteral("P8VG"));
    QCOMPARE(InputValidator::stripProductCodePrefix(QStringLiteral(" P8VG ")), QStringLiteral("P8VG"));
    QCOMPARE(BuildProfile::normalizeProductCode(QStringLiteral("ctr-h-p8vg")), QStringLiteral("P8VG"));
    QCOMPARE(BuildProfile::normalizeProductCode(QStringLiteral("p8vg")), QStringLiteral("P8VG"));

    QVERIFY(!InputValidator::validateProductCode(QStringLiteral("P8VG")).hasErrors());
    QVERIFY(!InputValidator::validateProductCode(QStringLiteral("CTR-H-p8vg")).hasErrors());
    QVERIFY(InputValidator::validateProductCode(QStringLiteral("")).hasErrors());
    QVERIFY(InputValidator::validateProductCode(QStringLiteral("P8V")).hasErrors());
    QVERIFY(InputValidator::validateProductCode(QStringLiteral("P8VGX")).hasErrors());
    QVERIFY(InputValidator::validateProductCode(QStringLiteral("P8-G")).hasErrors());
    QVERIFY(hasFieldMessage(InputValidator::validateProductCode(QStringLiteral("P8-G")),
                            QStringLiteral("productCode")));
}

void TestModels::metadataFieldValidation()
{
    QString reason;
    QVERIFY(BuildProfile::checkDisplayTitle(QString(63, QLatin1Char('A')), &reason));
    QVERIFY(!BuildProfile::checkDisplayTitle(QString(64, QLatin1Char('A')), &reason));
    QVERIFY(reason.contains(QStringLiteral("63")));
    QVERIFY(BuildProfile::checkPublisher(QString(63, QChar::fromUcs2(0x00E9)), &reason));
    QVERIFY(!BuildProfile::checkPublisher(QString(64, QChar::fromUcs2(0x00E9)), &reason));
    QVERIFY(!BuildProfile::checkDisplayTitle(QStringLiteral("   "), &reason));
    QVERIFY(!BuildProfile::checkDisplayTitle(QStringLiteral("Line\nBreak"), &reason));
    QVERIFY(!BuildProfile::checkDisplayTitle(QStringLiteral("Bell") + QChar::fromUcs2(0x0007), &reason));
    QVERIFY(BuildProfile::checkDisplayTitle(QStringLiteral("Celeste — 星"), &reason));
    // Explicit surrogate pairs: 31 emoji = 62 UTF-16 units.
    const QString emojiPair = QString(QChar::fromUcs2(0xD83D)) + QChar::fromUcs2(0xDE00);
    QVERIFY(BuildProfile::checkDisplayTitle(emojiPair.repeated(31), &reason));
    QVERIFY(!BuildProfile::checkDisplayTitle(emojiPair.repeated(32), &reason));

    const ValidationResult badTitle = InputValidator::validateDisplayTitle(QString());
    QVERIFY(badTitle.hasErrors());
    QVERIFY(hasFieldMessage(badTitle, QStringLiteral("displayTitle")));
    QVERIFY(!badTitle.errors().isEmpty());
    QVERIFY(!InputValidator::validateDisplayTitle(QStringLiteral("My Game")).hasErrors());
    const ValidationResult badPublisher = InputValidator::validatePublisher(QString(64, QLatin1Char('P')));
    QVERIFY(hasFieldMessage(badPublisher, QStringLiteral("publisher")));

    QVERIFY(BuildProfile::checkInternalTitle(QStringLiteral("P8VCGame"), &reason));
    QVERIFY(BuildProfile::checkInternalTitle(QStringLiteral("P8VC Game.v1_x-y"), &reason));
    QVERIFY(BuildProfile::checkInternalTitle(QString(64, QLatin1Char('A')), &reason));
    QVERIFY(!BuildProfile::checkInternalTitle(QString(65, QLatin1Char('A')), &reason));
    QVERIFY(!BuildProfile::checkInternalTitle(QStringLiteral(""), &reason));
    QVERIFY(!BuildProfile::checkInternalTitle(QStringLiteral("Bad/Slash"), &reason));
    QVERIFY(!BuildProfile::checkInternalTitle(QStringLiteral("P8VC→"), &reason));
    QVERIFY(hasFieldMessage(InputValidator::validateInternalTitle(QStringLiteral("Bad/Slash")),
                            QStringLiteral("internalTitle")));

    QVERIFY(InputValidator::validateProfileId(QString()).hasErrors());
    QVERIFY(InputValidator::validateProfileId(QStringLiteral("..")).hasErrors());
    QVERIFY(InputValidator::validateProfileId(QStringLiteral("a/b")).hasErrors());
    QVERIFY(InputValidator::validateProfileId(QStringLiteral("a\nb")).hasErrors());
    QVERIFY(!InputValidator::validateProfileId(QStringLiteral("pro file ü")).hasErrors());
    QVERIFY(InputValidator::validateProfileName(QStringLiteral("   ")).hasErrors());
    QVERIFY(InputValidator::validateProfileName(QStringLiteral("Bad\nName")).hasErrors());
    QVERIFY(!InputValidator::validateProfileName(QStringLiteral("My Game 星")).hasErrors());
}

void TestModels::uniqueIdValidationAndCollisions()
{
    {
        const ValidationResult result = InputValidator::validateUniqueId(
            QStringLiteral("0xF8C73"), PackageMode::SelectedCart);
        QVERIFY(!result.hasErrors());
        QVERIFY(result.hasWarnings());
        QVERIFY(hasFieldMessage(result, QStringLiteral("uniqueId"), CheckSeverity::Warning));
        QVERIFY(result.messages.first().message.contains(QStringLiteral("shared")));
    }
    {
        const ValidationResult result = InputValidator::validateUniqueId(
            QStringLiteral("0xF8C71"), PackageMode::SelectedCart);
        QVERIFY(result.hasErrors());
        QVERIFY(result.messages.first().message.contains(QStringLiteral("counter")));
    }
    {
        const ValidationResult result = InputValidator::validateUniqueId(
            QStringLiteral("0xF8C72"), PackageMode::SelectedCart);
        QVERIFY(result.hasErrors());
        QVERIFY(result.messages.first().message.contains(QStringLiteral("Starfall")));
    }
    {
        const ValidationResult result = InputValidator::validateUniqueId(
            QStringLiteral("0xF8C72"), PackageMode::StarfallRuntime);
        QVERIFY(!result.hasErrors());
        QVERIFY(!result.hasWarnings());
    }
    {
        const ValidationResult result = InputValidator::validateUniqueId(
            QStringLiteral("0xF8C73"), PackageMode::StarfallRuntime);
        QVERIFY(!result.hasErrors());
        QVERIFY(result.hasWarnings());
    }
    {
        const ValidationResult result = InputValidator::validateUniqueId(
            QStringLiteral("garbage"), PackageMode::SelectedCart);
        QVERIFY(result.hasErrors());
    }

    BuildProfile first = BuildProfile::create(PackageMode::SelectedCart, QStringLiteral("a"));
    first.name = QStringLiteral("Game A");
    first.uniqueId = QStringLiteral("0xF8C70");
    BuildProfile second = BuildProfile::create(PackageMode::SelectedCart, QStringLiteral("b"));
    second.name = QStringLiteral("Game B");
    second.uniqueId = QStringLiteral("f8c70");
    BuildProfile reserved = BuildProfile::create(PackageMode::SelectedCart, QStringLiteral("c"));
    reserved.name = QStringLiteral("Broken");
    reserved.uniqueId = QStringLiteral("bad");

    {
        const ValidationResult result = InputValidator::validateUniqueId(
            QStringLiteral("0xF8C70"), PackageMode::SelectedCart, { first, second, reserved }, QStringLiteral("a"));
        QVERIFY(!result.hasErrors());
        QCOMPARE(result.messages.size(), 1);
        QVERIFY(result.messages.first().severity == CheckSeverity::Warning);
        QVERIFY(result.messages.first().message.contains(QStringLiteral("Game B")));
        QVERIFY(!result.messages.first().message.contains(QStringLiteral("Game A")));
    }
    {
        const ValidationResult result = InputValidator::validateUniqueId(
            QStringLiteral("0xF8C70"), PackageMode::SelectedCart, { first, second }, QString());
        QCOMPARE(result.messages.size(), 2);
    }
    {
        const ValidationResult result = InputValidator::validateUniqueId(
            QStringLiteral("0xF8C70"), PackageMode::SelectedCart, { first }, QStringLiteral("a"));
        QVERIFY(!result.hasErrors());
        QVERIFY(!result.hasWarnings());
    }
    {
        BuildProfile runtime = BuildProfile::createStarfall(QStringLiteral("r1"));
        runtime.name = QStringLiteral("Starfall A");
        BuildProfile runtimeB = BuildProfile::createStarfall(QStringLiteral("r2"));
        runtimeB.name = QStringLiteral("Starfall B");
        const ValidationResult result = InputValidator::validateUniqueId(
            QStringLiteral("0xF8C72"), PackageMode::StarfallRuntime, { runtime, runtimeB }, QStringLiteral("r1"));
        QVERIFY(!result.hasErrors());
        QCOMPARE(result.messages.size(), 1);
        QVERIFY(result.messages.first().message.contains(QStringLiteral("Starfall B")));
    }
}

void TestModels::cartridgeValidation()
{
    QTemporaryDir temp;
    QVERIFY(temp.isValid());
    const QString repo = createRepo(temp.path() + QStringLiteral("/repo"));

    QVERIFY(!InputValidator::validateCartridge(repo, QStringLiteral("carts/starfall.p8")).hasErrors());
    QVERIFY(!InputValidator::validateCartridge(repo, repo + QStringLiteral("/carts/starfall.p8")).hasErrors());
    writeBytes(repo + QStringLiteral("/carts/crlf.p8"), QByteArray("pico-8 cartridge\r\n__lua__\r\nx=1\r\n"));
    QVERIFY(!InputValidator::validateCartridge(repo, QStringLiteral("carts/crlf.p8")).hasErrors());

    {
        const ValidationResult missing = InputValidator::validateCartridge(repo, QStringLiteral("carts/nope.p8"));
        QVERIFY(missing.hasErrors());
        QVERIFY(hasFieldMessage(missing, QStringLiteral("cartPath")));
    }
    QVERIFY(InputValidator::validateCartridge(repo, QString()).hasErrors());
    QVERIFY(InputValidator::validateCartridge(repo, QStringLiteral("carts")).hasErrors());

    writeBytes(repo + QStringLiteral("/carts/image.png"), QByteArray("not really png"));
    QVERIFY(InputValidator::validateCartridge(repo, QStringLiteral("carts/image.png")).hasErrors());

    writeBytes(repo + QStringLiteral("/carts/p8image.p8.png"), QByteArray("__lua__\nprint(1)\n"));
    {
        const ValidationResult result = InputValidator::validateCartridge(repo, QStringLiteral("carts/p8image.p8.png"));
        QVERIFY(result.hasErrors());
        QVERIFY(result.errors().join(QLatin1Char(' ')).contains(QStringLiteral("PNG")));
    }

    writeBytes(repo + QStringLiteral("/carts/disguised.p8"),
               QByteArray::fromHex("89504e470d0a1a0a") + QByteArray("rest"));
    {
        const ValidationResult result = InputValidator::validateCartridge(repo, QStringLiteral("carts/disguised.p8"));
        QVERIFY(result.hasErrors());
        QVERIFY(result.errors().join(QLatin1Char(' ')).contains(QStringLiteral("PNG")));
    }

    writeBytes(repo + QStringLiteral("/carts/plain.txt"), QByteArray("__lua__\nprint(1)\n"));
    QVERIFY(InputValidator::validateCartridge(repo, QStringLiteral("carts/plain.txt")).hasErrors());

    writeBytes(repo + QStringLiteral("/carts/nolua.p8"), QByteArray("print(1)\n"));
    {
        const ValidationResult result = InputValidator::validateCartridge(repo, QStringLiteral("carts/nolua.p8"));
        QVERIFY(result.hasErrors());
        QVERIFY(result.errors().join(QLatin1Char(' ')).contains(QStringLiteral("__lua__")));
    }

    writeBytes(repo + QStringLiteral("/carts/quoted.p8"), QByteArray("print(\"__lua__\")\n"));
    QVERIFY(InputValidator::validateCartridge(repo, QStringLiteral("carts/quoted.p8")).hasErrors());

    writeBytes(repo + QStringLiteral("/carts/empty.p8"), QByteArray());
    QVERIFY(InputValidator::validateCartridge(repo, QStringLiteral("carts/empty.p8")).hasErrors());

    // PNG cartridges are valid as .p8.png, .png or plain .png at 160x205.
    // Only the PNG signature, IHDR and dimensions need to be read.
    writeBytes(repo + QStringLiteral("/carts/cart.p8.png"), pngHeader(160, 205));
    QVERIFY(!InputValidator::validateCartridge(repo, QStringLiteral("carts/cart.p8.png")).hasErrors());
    writeBytes(repo + QStringLiteral("/carts/cart.png"), pngHeader(160, 205));
    QVERIFY(!InputValidator::validateCartridge(repo, QStringLiteral("carts/cart.png")).hasErrors());
    writeBytes(repo + QStringLiteral("/carts/CART.P8.PNG"), pngHeader(160, 205));
    QVERIFY(!InputValidator::validateCartridge(repo, QStringLiteral("carts/CART.P8.PNG")).hasErrors());
    writeBytes(repo + QStringLiteral("/carts/CART.PNG"), pngHeader(160, 205));
    QVERIFY(!InputValidator::validateCartridge(repo, QStringLiteral("carts/CART.PNG")).hasErrors());

    writeBytes(repo + QStringLiteral("/carts/small.p8.png"), pngHeader(64, 64));
    {
        const ValidationResult result =
            InputValidator::validateCartridge(repo, QStringLiteral("carts/small.p8.png"));
        QVERIFY(result.hasErrors());
        const QString message = result.errors().join(QLatin1Char(' '));
        QVERIFY2(message.contains(QStringLiteral("160x205")), qPrintable(message));
        QVERIFY2(message.contains(QStringLiteral("64x64")), qPrintable(message));
    }
    writeBytes(repo + QStringLiteral("/carts/small.png"), pngHeader(160, 204));
    {
        const ValidationResult result =
            InputValidator::validateCartridge(repo, QStringLiteral("carts/small.png"));
        QVERIFY(result.hasErrors());
        QVERIFY(result.errors().join(QLatin1Char(' ')).contains(QStringLiteral("160x205")));
    }
    writeBytes(repo + QStringLiteral("/carts/truncated.png"),
               QByteArray::fromHex("89504e470d0a1a0a"));
    {
        const ValidationResult result =
            InputValidator::validateCartridge(repo, QStringLiteral("carts/truncated.png"));
        QVERIFY(result.hasErrors());
        const QString message = result.errors().join(QLatin1Char(' '));
        QVERIFY2(message.contains(QStringLiteral("truncated")), qPrintable(message));
        QVERIFY2(message.contains(QStringLiteral("PNG")), qPrintable(message));
    }
    writeBytes(repo + QStringLiteral("/carts/renamed-text.png"), QByteArray("__lua__\nprint(1)\n"));
    {
        const ValidationResult result =
            InputValidator::validateCartridge(repo, QStringLiteral("carts/renamed-text.png"));
        QVERIFY(result.hasErrors());
        const QString message = result.errors().join(QLatin1Char(' '));
        QVERIFY2(message.contains(QStringLiteral("PNG")), qPrintable(message));
        QVERIFY2(message.contains(QStringLiteral(".p8")), qPrintable(message));
    }
    writeBytes(repo + QStringLiteral("/carts/renamed-text.p8.png"), QByteArray("__lua__\nprint(1)\n"));
    QVERIFY(InputValidator::validateCartridge(repo, QStringLiteral("carts/renamed-text.p8.png")).hasErrors());
}

void TestModels::menuIconsAndAudioValidation()
{
    QTemporaryDir temp;
    QVERIFY(temp.isValid());
    const QString repo = createRepo(temp.path() + QStringLiteral("/repo"));
    const QString iconsDir = repo + QStringLiteral("/assets/icons");
    const QString audioDir = repo + QStringLiteral("/assets/audio");

    QVERIFY(!InputValidator::validateMenuIcons(repo, QString()).hasErrors());
    QVERIFY(!InputValidator::validateMenuAudio(repo, QString()).hasErrors());
    QVERIFY(InputValidator::validateMenuIcons(repo, QStringLiteral("assets/icons")).hasErrors());
    QVERIFY(InputValidator::validateMenuAudio(repo, QStringLiteral("assets/audio")).hasErrors());

    makeBclim(iconsDir + QStringLiteral("/icon_resume_00.bclim"), 32);
    makeBclim(iconsDir + QStringLiteral("/icon_reset_00.bclim"), 64);
    makeBclim(iconsDir + QStringLiteral("/icon_save_00.bclim"), 64);
    {
        const MenuIconsValidation inspection = InputValidator::inspectMenuIcons(repo, QStringLiteral("assets/icons"));
        QCOMPARE(inspection.files.size(), 3);
        QVERIFY(inspection.ok());
        QCOMPARE(inspection.files.at(0).name, QStringLiteral("icon_resume_00.bclim"));
        QVERIFY(inspection.files.at(0).detail.contains(QStringLiteral("32x32")));
        QVERIFY(inspection.files.at(1).detail.contains(QStringLiteral("64x64")));
        QVERIFY(inspection.files.at(0).path.startsWith(iconsDir));
        QVERIFY(!InputValidator::validateMenuIcons(repo, QStringLiteral("assets/icons")).hasErrors());
        QVERIFY(!InputValidator::validateMenuIcons(repo, QStringLiteral("assets/icons")).hasWarnings());
    }

    QVERIFY(QFile::remove(iconsDir + QStringLiteral("/icon_save_00.bclim")));
    {
        const ValidationResult result = InputValidator::validateMenuIcons(repo, QStringLiteral("assets/icons"));
        QVERIFY(result.hasErrors());
        QVERIFY(hasFieldMessage(result, QStringLiteral("menuIconsDir")));
        const MenuIconsValidation inspection = InputValidator::inspectMenuIcons(repo, QStringLiteral("assets/icons"));
        QVERIFY(!inspection.ok());
        QVERIFY(!inspection.files.at(2).ok);
        QVERIFY(inspection.files.at(2).detail.contains(QStringLiteral("Missing")));
    }

    writeBytes(iconsDir + QStringLiteral("/icon_reset_00.bclim"), QByteArray(100, '\0'));
    {
        const MenuIconsValidation inspection = InputValidator::inspectMenuIcons(repo, QStringLiteral("assets/icons"));
        QVERIFY(!inspection.files.at(1).ok);
        QVERIFY(inspection.files.at(1).detail.contains(QStringLiteral("4136")));
        QVERIFY(inspection.files.at(1).detail.contains(QStringLiteral("100")));
    }

    makeBclim(iconsDir + QStringLiteral("/icon_resume_00.bclim"), 32, QByteArrayLiteral("XXXX"));
    {
        const MenuIconsValidation inspection = InputValidator::inspectMenuIcons(repo, QStringLiteral("assets/icons"));
        QVERIFY(!inspection.files.at(0).ok);
        QVERIFY(inspection.files.at(0).detail.contains(QStringLiteral("CLIM")));
    }

    makeBclim(iconsDir + QStringLiteral("/icon_resume_00.bclim"), 32, QByteArrayLiteral("CLIM"), 64, 32, 2);
    {
        const MenuIconsValidation inspection = InputValidator::inspectMenuIcons(repo, QStringLiteral("assets/icons"));
        QVERIFY(!inspection.files.at(0).ok);
        QVERIFY(inspection.files.at(0).detail.contains(QStringLiteral("dimensions")));
    }

    makeBclim(iconsDir + QStringLiteral("/icon_save_00.bclim"), 64, QByteArrayLiteral("CLIM"), -1, -1, 1);
    {
        const MenuIconsValidation inspection = InputValidator::inspectMenuIcons(repo, QStringLiteral("assets/icons"));
        QVERIFY(!inspection.files.at(2).ok);
        QVERIFY(inspection.files.at(2).detail.contains(QStringLiteral("format")));
    }

    {
        const MenuIconsValidation inspection =
            InputValidator::inspectMenuIcons(repo, QStringLiteral("assets/missing-icons"));
        QCOMPARE(inspection.files.size(), 3);
        QVERIFY(!inspection.ok());
        QVERIFY(inspection.files.at(0).detail.contains(QStringLiteral("does not exist")));
        QVERIFY(InputValidator::validateMenuIcons(repo, QStringLiteral("assets/missing-icons")).hasErrors());
    }
    writeBytes(repo + QStringLiteral("/assets/iconfile"), QByteArray("x"));
    QVERIFY(InputValidator::validateMenuIcons(repo, QStringLiteral("assets/iconfile")).hasErrors());

    // Audio files: five required names, nonempty, even length, <= 128000 bytes.
    const QStringList audioNames = {
        QStringLiteral("menu_open.pcm"), QStringLiteral("menu_move.pcm"),
        QStringLiteral("menu_accept.pcm"), QStringLiteral("menu_back.pcm"),
        QStringLiteral("menu_dialog.pcm"),
    };
    const QList<qint64> audioSizes = { 320, 128, 128000, 640, 2 };
    for (int i = 0; i < audioNames.size(); ++i)
        writePcm(audioDir + QLatin1Char('/') + audioNames.at(i), audioSizes.at(i));
    {
        const MenuAudioValidation inspection = InputValidator::inspectMenuAudio(repo, QStringLiteral("assets/audio"));
        QCOMPARE(inspection.files.size(), 5);
        QVERIFY(inspection.ok());
        QCOMPARE(inspection.files.at(0).name, QStringLiteral("menu_open.pcm"));
        QVERIFY(inspection.files.at(0).detail.contains(QStringLiteral("320")));
        QVERIFY(!InputValidator::validateMenuAudio(repo, QStringLiteral("assets/audio")).hasErrors());
    }

    writePcm(audioDir + QStringLiteral("/menu_open.pcm"), 0);
    writePcm(audioDir + QStringLiteral("/menu_move.pcm"), 3);
    writePcm(audioDir + QStringLiteral("/menu_accept.pcm"), 128002);
    QVERIFY(QFile::remove(audioDir + QStringLiteral("/menu_back.pcm")));
    {
        const MenuAudioValidation inspection = InputValidator::inspectMenuAudio(repo, QStringLiteral("assets/audio"));
        QVERIFY(!inspection.ok());
        QVERIFY(!inspection.files.at(0).ok);
        QVERIFY(inspection.files.at(0).detail.contains(QStringLiteral("empty")));
        QVERIFY(!inspection.files.at(1).ok);
        QVERIFY(inspection.files.at(1).detail.contains(QStringLiteral("even")));
        QVERIFY(!inspection.files.at(2).ok);
        QVERIFY(inspection.files.at(2).detail.contains(QStringLiteral("128000")));
        QVERIFY(!inspection.files.at(3).ok);
        QVERIFY(inspection.files.at(3).detail.contains(QStringLiteral("Missing")));
        QVERIFY(inspection.files.at(4).ok);

        const ValidationResult result = InputValidator::validateMenuAudio(repo, QStringLiteral("assets/audio"));
        QVERIFY(result.hasErrors());
        QCOMPARE(result.errors().size(), 4);
        QVERIFY(hasFieldMessage(result, QStringLiteral("menuAudioDir")));
    }
    {
        const MenuAudioValidation inspection =
            InputValidator::inspectMenuAudio(repo, QStringLiteral("assets/missing-audio"));
        QCOMPARE(inspection.files.size(), 5);
        QVERIFY(!inspection.ok());
        QCOMPARE(InputValidator::validateMenuAudio(repo, QStringLiteral("assets/missing-audio")).errors().size(), 5);
    }
}

void TestModels::customIconAndDirectoryValidation()
{
    QTemporaryDir temp;
    QVERIFY(temp.isValid());
    const QString repo = createRepo(temp.path() + QStringLiteral("/repo"));

    QVERIFY(!InputValidator::validateCustomIcon(repo, QString()).hasErrors());
    QVERIFY(!InputValidator::validateCustomIcon(repo, QString()).hasWarnings());

    const QString icon48 = repo + QStringLiteral("/assets/icon48.png");
    const QString icon32 = repo + QStringLiteral("/assets/icon32.png");
    QVERIFY(makeIconImage(icon48, 48, 48));
    QVERIFY(makeIconImage(icon32, 32, 32));
    QVERIFY(!InputValidator::validateCustomIcon(repo, QStringLiteral("assets/icon48.png")).hasErrors());
    QVERIFY(!InputValidator::validateCustomIcon(repo, QStringLiteral("assets/icon48.png")).hasWarnings());
    {
        const ValidationResult result = InputValidator::validateCustomIcon(repo, QStringLiteral("assets/icon32.png"));
        QVERIFY(!result.hasErrors());
        QVERIFY(result.hasWarnings());
        QVERIFY(result.messages.first().message.contains(QStringLiteral("32x32")));
        QVERIFY(result.messages.first().message.contains(QStringLiteral("48x48")));
        QVERIFY(hasFieldMessage(result, QStringLiteral("customIconPath"), CheckSeverity::Warning));
    }
    writeBytes(repo + QStringLiteral("/assets/bad.png"), QByteArray("not an image"));
    QVERIFY(InputValidator::validateCustomIcon(repo, QStringLiteral("assets/bad.png")).hasErrors());
    QVERIFY(InputValidator::validateCustomIcon(repo, QStringLiteral("assets/missing.png")).hasErrors());
    QVERIFY(InputValidator::validateCustomIcon(repo, QStringLiteral("assets")).hasErrors());

    // Output directory validation.
    QVERIFY(InputValidator::validateOutputDirectory(repo, QString()).hasErrors());
    QDir().mkpath(repo + QStringLiteral("/out"));
    QVERIFY(!InputValidator::validateOutputDirectory(repo, QStringLiteral("out")).hasErrors());
    QVERIFY(!InputValidator::validateOutputDirectory(repo, QStringLiteral("nested/new/out")).hasErrors());
    writeBytes(repo + QStringLiteral("/out-file"), QByteArray("x"));
    QVERIFY(InputValidator::validateOutputDirectory(repo, QStringLiteral("out-file")).hasErrors());
    QVERIFY(InputValidator::validateOutputDirectory(repo, QStringLiteral("out-file/child")).hasErrors());
    {
        const QString locked = repo + QStringLiteral("/locked");
        QDir().mkpath(locked);
        const QFileDevice::Permissions original = QFile::permissions(locked);
        QFile::setPermissions(locked, original & ~(QFileDevice::WriteOwner | QFileDevice::WriteGroup
                                                   | QFileDevice::WriteOther));
        if (!QFileInfo(locked).isWritable()) {
            const ValidationResult result =
                InputValidator::validateOutputDirectory(repo, QStringLiteral("locked"));
            QVERIFY(result.hasErrors());
            QVERIFY(hasFieldMessage(result, QStringLiteral("outputDir")));
        }
        QFile::setPermissions(locked, original);
    }

    // Build directory validation.
    QVERIFY(!InputValidator::validateBuildDirectory(repo, QString()).hasErrors());
    QVERIFY(!InputValidator::validateBuildDirectory(repo, QStringLiteral("fresh-build")).hasErrors());
    QVERIFY(InputValidator::validateBuildDirectory(repo, QStringLiteral("out-file")).hasErrors());
    QDir().mkpath(repo + QStringLiteral("/not-a-build"));
    QVERIFY(!InputValidator::validateBuildDirectory(repo, QStringLiteral("not-a-build")).hasErrors());

    // Standalone working directories do not need Meson metadata. The legacy
    // controller performs its own ownership check before reconfiguring one.
    const QString validBuild = repo + QStringLiteral("/build/valid-build");
    writeFakeMesonTree(validBuild, repo, QStringLiteral("pico8-virtual-console"), true);
    QVERIFY(!InputValidator::validateBuildDirectory(repo, QStringLiteral("build/valid-build")).hasErrors());
    QVERIFY(!InputValidator::validateBuildDirectory(repo, QStringLiteral("build/unrelated-project")).hasErrors());

    // Full profile validation.
    InputValidator validator(repo);
    BuildProfile valid = validGameProfile(repo);
    {
        const ValidationResult result = validator.validate(valid);
        QVERIFY2(!result.hasErrors(), qPrintable(result.errors().join(QStringLiteral("; "))));
        QVERIFY(!result.hasWarnings());
    }
    {
        BuildProfile defaults = BuildProfile::create(PackageMode::SelectedCart, QStringLiteral("profile-default"));
        defaults.outputDir = repo + QStringLiteral("/out");
        const ValidationResult result = validator.validate(defaults);
        QVERIFY2(!result.hasErrors(), qPrintable(result.errors().join(QStringLiteral("; "))));
        QVERIFY(result.hasWarnings());
        QVERIFY(hasFieldMessage(result, QStringLiteral("uniqueId"), CheckSeverity::Warning));
    }
    {
        BuildProfile runtime = BuildProfile::createStarfall(QStringLiteral("runtime-1"));
        runtime.outputDir = repo + QStringLiteral("/out");
        const ValidationResult result = validator.validate(runtime);
        QVERIFY2(!result.hasErrors(), qPrintable(result.errors().join(QStringLiteral("; "))));
        QVERIFY(!result.hasWarnings());
    }
    {
        BuildProfile broken = BuildProfile::create(PackageMode::SelectedCart, QStringLiteral("broken"));
        broken.name.clear();
        broken.cartPath = QStringLiteral("carts/missing.p8");
        broken.displayTitle = QString();
        broken.publisher = QString();
        broken.internalTitle = QStringLiteral("bad/title");
        broken.productCode = QStringLiteral("X");
        broken.uniqueId = QStringLiteral("nope");
        broken.outputDir.clear();
        broken.buildDir = QStringLiteral("out-file");
        broken.menuIconsDir = QStringLiteral("assets/missing-icons");
        broken.menuAudioDir = QStringLiteral("assets/missing-audio");
        const ValidationResult result = validator.validate(broken);
        QVERIFY(result.hasErrors());
        QVERIFY(hasFieldMessage(result, QStringLiteral("name")));
        QVERIFY(hasFieldMessage(result, QStringLiteral("cartPath")));
        QVERIFY(hasFieldMessage(result, QStringLiteral("displayTitle")));
        QVERIFY(hasFieldMessage(result, QStringLiteral("publisher")));
        QVERIFY(hasFieldMessage(result, QStringLiteral("internalTitle")));
        QVERIFY(hasFieldMessage(result, QStringLiteral("productCode")));
        QVERIFY(hasFieldMessage(result, QStringLiteral("uniqueId")));
        QVERIFY(hasFieldMessage(result, QStringLiteral("outputDir")));
        QVERIFY(hasFieldMessage(result, QStringLiteral("buildDir")));
        QVERIFY(hasFieldMessage(result, QStringLiteral("menuIconsDir")));
        QVERIFY(hasFieldMessage(result, QStringLiteral("menuAudioDir")));
    }
    {
        BuildProfile collision = validGameProfile(repo, QStringLiteral("collision"));
        collision.buildDir = QStringLiteral("build/valid-build");
        collision.outputDir = QStringLiteral("build/valid-build");
        const ValidationResult result = validator.validate(collision);
        QVERIFY(!result.hasErrors());
        QVERIFY(hasFieldMessage(result, QStringLiteral("outputDir"), CheckSeverity::Warning));
        bool foundCollisionWarning = false;
        for (const ValidationMessage& message : result.messages) {
            if (message.field == QStringLiteral("outputDir") && message.severity == CheckSeverity::Warning
                && message.message.contains(QStringLiteral("same as the build directory"))) {
                foundCollisionWarning = true;
            }
        }
        QVERIFY(foundCollisionWarning);
    }
}

void TestModels::profileStoreRoundTripAndRelativePaths()
{
    QTemporaryDir temp;
    QVERIFY(temp.isValid());
    const QString repo = createRepo(temp.path() + QStringLiteral("/repo"));
    QDir().mkpath(repo + QStringLiteral("/assets"));
    QDir().mkpath(repo + QStringLiteral("/out"));
    const QString profilesRoot = temp.path() + QStringLiteral("/profiles");

    ProfileStore store(repo, profilesRoot);
    QCOMPARE(store.repoRoot(), QDir::cleanPath(repo));
    QCOMPARE(store.profilesRoot(), QDir::cleanPath(profilesRoot));

    BuildProfile profile = BuildProfile::create(PackageMode::SelectedCart, QStringLiteral("profile-1"));
    profile.name = QStringLiteral("My Game");
    profile.cartPath = repo + QStringLiteral("/carts/starfall.p8");
    profile.customIconPath = repo + QStringLiteral("/assets/icon.png");
    profile.menuIconsDir = repo + QStringLiteral("/assets/icons");
    profile.menuAudioDir = repo + QStringLiteral("/assets/audio");
    profile.outputDir = repo + QStringLiteral("/out");
    profile.buildDir = repo + QStringLiteral("/build/custom");
    profile.uniqueId = QStringLiteral("0xF8C70");

    QString error = QStringLiteral("stale");
    QVERIFY2(store.save(profile, &error), qPrintable(error));
    QVERIFY(error.isEmpty());

    const QString path = store.profilePath(QStringLiteral("profile-1"));
    QCOMPARE(path, QDir(profilesRoot).filePath(QStringLiteral("profile-1.json")));
    QVERIFY(QFileInfo::exists(path));

    const QJsonObject raw = QJsonDocument::fromJson(readBytes(path)).object();
    QCOMPARE(raw.value(QStringLiteral("schemaVersion")).toInt(), 1);
    QCOMPARE(raw.value(QStringLiteral("id")).toString(), QStringLiteral("profile-1"));
    QCOMPARE(raw.value(QStringLiteral("cartPath")).toString(), QStringLiteral("carts/starfall.p8"));
    QCOMPARE(raw.value(QStringLiteral("customIconPath")).toString(), QStringLiteral("assets/icon.png"));
    QCOMPARE(raw.value(QStringLiteral("menuIconsDir")).toString(), QStringLiteral("assets/icons"));
    QCOMPARE(raw.value(QStringLiteral("menuAudioDir")).toString(), QStringLiteral("assets/audio"));
    QCOMPARE(raw.value(QStringLiteral("outputDir")).toString(), QStringLiteral("out"));
    QCOMPARE(raw.value(QStringLiteral("buildDir")).toString(), QStringLiteral("build/custom"));
    QVERIFY(!raw.value(QStringLiteral("createdAt")).toString().isEmpty());
    QVERIFY(!raw.value(QStringLiteral("updatedAt")).toString().isEmpty());

    QString loadError = QStringLiteral("stale");
    auto loaded = store.load(QStringLiteral("profile-1"), &loadError);
    QVERIFY2(loaded.has_value(), qPrintable(loadError));
    QVERIFY(loadError.isEmpty());
    QCOMPARE(loaded->id, QStringLiteral("profile-1"));
    QCOMPARE(loaded->name, QStringLiteral("My Game"));
    QCOMPARE(loaded->cartPath, QDir::cleanPath(repo + QStringLiteral("/carts/starfall.p8")));
    QCOMPARE(loaded->customIconPath, QDir::cleanPath(repo + QStringLiteral("/assets/icon.png")));
    QCOMPARE(loaded->menuIconsDir, QDir::cleanPath(repo + QStringLiteral("/assets/icons")));
    QCOMPARE(loaded->menuAudioDir, QDir::cleanPath(repo + QStringLiteral("/assets/audio")));
    QCOMPARE(loaded->outputDir, QDir::cleanPath(repo + QStringLiteral("/out")));
    QCOMPARE(loaded->buildDir, QDir::cleanPath(repo + QStringLiteral("/build/custom")));
    QCOMPARE(loaded->createdAt, raw.value(QStringLiteral("createdAt")).toString());
    QCOMPARE(loaded->updatedAt, raw.value(QStringLiteral("updatedAt")).toString());
    QCOMPARE(store.recentProfiles().first(), QStringLiteral("profile-1"));

    // Outside-repo paths stay absolute; relative inputs become repo-relative.
    BuildProfile outside = BuildProfile::create(PackageMode::SelectedCart, QStringLiteral("profile-2"));
    outside.name = QStringLiteral("Outside Paths");
    outside.cartPath = QStringLiteral("carts/starfall.p8");
    outside.outputDir = temp.path() + QStringLiteral("/outside out");
    outside.buildDir = temp.path() + QStringLiteral("/outside-build");
    outside.uniqueId = QStringLiteral("0xF8C70");
    outside.createdAt = QStringLiteral("2020-01-01T00:00:00.000Z");
    QVERIFY2(store.save(outside, &error), qPrintable(error));
    const QJsonObject rawOutside = QJsonDocument::fromJson(readBytes(store.profilePath(outside.id))).object();
    QCOMPARE(rawOutside.value(QStringLiteral("cartPath")).toString(), QStringLiteral("carts/starfall.p8"));
    QCOMPARE(rawOutside.value(QStringLiteral("outputDir")).toString(),
             QDir::cleanPath(temp.path() + QStringLiteral("/outside out")));
    QCOMPARE(rawOutside.value(QStringLiteral("createdAt")).toString(), QStringLiteral("2020-01-01T00:00:00.000Z"));
    auto loadedOutside = store.load(outside.id, &error);
    QVERIFY(loadedOutside.has_value());
    QCOMPARE(loadedOutside->cartPath, QDir::cleanPath(repo + QStringLiteral("/carts/starfall.p8")));
    QCOMPARE(loadedOutside->outputDir, QDir::cleanPath(temp.path() + QStringLiteral("/outside out")));
    QCOMPARE(loadedOutside->buildDir, QDir::cleanPath(temp.path() + QStringLiteral("/outside-build")));

    // Saving over an existing profile is atomic and replaces contents.
    BuildProfile updated = *loaded;
    updated.displayTitle = QStringLiteral("Updated Title");
    QVERIFY2(store.save(updated, &error), qPrintable(error));
    auto reloaded = store.load(QStringLiteral("profile-1"), &error);
    QVERIFY(reloaded.has_value());
    QCOMPARE(reloaded->displayTitle, QStringLiteral("Updated Title"));
    QVERIFY(QFileInfo::exists(path));

    // Portable/resolve helpers.
    QCOMPARE(store.portablePath(repo + QStringLiteral("/carts/x.p8")), QStringLiteral("carts/x.p8"));
    QCOMPARE(store.portablePath(QStringLiteral("carts/x.p8")), QStringLiteral("carts/x.p8"));
    QCOMPARE(store.portablePath(QString()), QString());
    QCOMPARE(store.resolvePath(QStringLiteral("carts/x.p8")),
             QDir::cleanPath(repo + QStringLiteral("/carts/x.p8")));
    QCOMPARE(store.resolvePath(QString()), QString());
    QCOMPARE(store.resolvePath(temp.path() + QStringLiteral("/other")),
             QDir::cleanPath(temp.path() + QStringLiteral("/other")));
    QCOMPARE(store.portablePath(temp.path() + QStringLiteral("/other")),
             QDir::cleanPath(temp.path() + QStringLiteral("/other")));
    QCOMPARE(store.portablePath(QStringLiteral("../outside-rel")),
             QDir::cleanPath(QDir(repo).filePath(QStringLiteral("../outside-rel"))));

    BuildProfile missingId;
    missingId.id.clear();
    QVERIFY(!store.save(missingId, &error));
    QVERIFY(!error.isEmpty());
    QVERIFY(!store.load(QStringLiteral("missing"), &error).has_value());
    QVERIFY(!error.isEmpty());
    QVERIFY(!store.load(QString(), &error).has_value());
    QVERIFY(!error.isEmpty());
    const QStringList entries = QDir(profilesRoot).entryList(QDir::Files | QDir::Hidden, QDir::Name);
    for (const QString& entry : entries)
        QVERIFY(!entry.startsWith(QStringLiteral("profile-1.json.")));
}

void TestModels::profileStoreWeirdPathsAndRecents()
{
    QTemporaryDir temp;
    QVERIFY(temp.isValid());
    const QString repo = createRepo(temp.path() + QStringLiteral("/repo with spaces ü #1 & ; [x]"));
    const QString profilesRoot = temp.path() + QStringLiteral("/profiles ü #2");
    ProfileStore store(repo, profilesRoot);

    const QString weirdId = QStringLiteral("profile ü/../evil & ; [x]");
    BuildProfile profile = BuildProfile::create(PackageMode::SelectedCart, weirdId);
    profile.name = QStringLiteral("Ünïcode Game 星");
    profile.cartPath = repo + QStringLiteral("/carts/starfall.p8");
    profile.outputDir = repo + QStringLiteral("/out");
    profile.uniqueId = QStringLiteral("0xF8C70");

    QString error;
    QVERIFY2(store.save(profile, &error), qPrintable(error));
    const QString path = store.profilePath(weirdId);
    QVERIFY(!path.isEmpty());
    QVERIFY(path.startsWith(QDir::cleanPath(profilesRoot) + QLatin1Char('/')));
    QCOMPARE(QFileInfo(path).absolutePath(), QDir::cleanPath(profilesRoot));
    QVERIFY(!path.contains(QStringLiteral("/../")));
    QVERIFY(!path.contains(QLatin1Char('\\')));
    QVERIFY(!QFileInfo(path).fileName().contains(QStringLiteral("..")));
    QVERIFY(QFileInfo::exists(path));
    QVERIFY(QFileInfo::exists(profilesRoot + QStringLiteral("/settings.ini")));
    QVERIFY(!QDir(repo + QStringLiteral("/build")).exists());

    auto loaded = store.load(weirdId, &error);
    QVERIFY2(loaded.has_value(), qPrintable(error));
    QCOMPARE(loaded->id, weirdId);
    QCOMPARE(loaded->name, QStringLiteral("Ünïcode Game 星"));
    QCOMPARE(loaded->cartPath, QDir::cleanPath(repo + QStringLiteral("/carts/starfall.p8")));

    QString listError;
    auto all = store.loadAll(&listError);
    QVERIFY(listError.isEmpty());
    QCOMPARE(all.size(), 1);
    QCOMPARE(all.first().id, weirdId);

    // Simple safe ids map directly to their filename.
    const QString safeId = QStringLiteral("abc-123_x.y");
    QCOMPARE(store.profilePath(safeId), QDir(profilesRoot).filePath(safeId + QStringLiteral(".json")));

    // Recent cartridges and profiles persist and deduplicate.
    const QString cartA = QStringLiteral("/tmp/My Cart ü #;&[x].p8");
    const QString cartB = QStringLiteral("/tmp/other cart.p8");
    store.addRecentCartridge(cartA);
    store.addRecentCartridge(cartB);
    store.addRecentCartridge(cartA);
    QCOMPARE(store.recentCartridges(), QStringList({ cartA, cartB }));
    ProfileStore otherInstance(repo, profilesRoot);
    QCOMPARE(otherInstance.recentCartridges(), QStringList({ cartA, cartB }));
    for (int i = 0; i < 12; ++i)
        store.addRecentCartridge(QStringLiteral("/tmp/recent-%1.p8").arg(i));
    QCOMPARE(store.recentCartridges().size(), 10);
    QCOMPARE(store.recentCartridges().first(), QStringLiteral("/tmp/recent-11.p8"));
    QVERIFY(!store.recentCartridges().contains(cartA));

    store.addRecentProfile(QStringLiteral("alpha"));
    store.addRecentProfile(QStringLiteral("beta"));
    store.addRecentProfile(QStringLiteral("alpha"));
    QCOMPARE(store.recentProfiles(), QStringList({ QStringLiteral("alpha"), QStringLiteral("beta"), weirdId }));
    store.addRecentProfile(QString());
    QCOMPARE(store.recentProfiles().size(), 3);

    QVERIFY(store.remove(weirdId, &error));
    QVERIFY(!QFileInfo::exists(path));
    QVERIFY(!store.recentProfiles().contains(weirdId));
    QVERIFY(!store.remove(weirdId, &error));
    QVERIFY(!error.isEmpty());

    // Two stores with distinct profilesRoot are isolated.
    const QString rootA = temp.path() + QStringLiteral("/isolated A");
    const QString rootB = temp.path() + QStringLiteral("/isolated B");
    ProfileStore storeA(repo, rootA);
    ProfileStore storeB(repo, rootB);
    BuildProfile onlyA = BuildProfile::create(PackageMode::SelectedCart, QStringLiteral("only-a"));
    onlyA.name = QStringLiteral("Only A");
    onlyA.cartPath = repo + QStringLiteral("/carts/starfall.p8");
    onlyA.outputDir = repo + QStringLiteral("/out");
    onlyA.uniqueId = QStringLiteral("0xF8C70");
    QVERIFY(storeA.save(onlyA, &error));
    storeA.addRecentCartridge(QStringLiteral("/tmp/a.p8"));
    QVERIFY(!storeB.load(QStringLiteral("only-a")).has_value());
    QVERIFY(storeB.loadAll().isEmpty());
    QVERIFY(storeB.recentCartridges().isEmpty());
    QVERIFY(storeB.recentProfiles().isEmpty());
    QVERIFY(QFileInfo::exists(rootA + QStringLiteral("/settings.ini")));
    QVERIFY(!QFileInfo::exists(rootB + QStringLiteral("/settings.ini")));
    QVERIFY(!QDir(repo + QStringLiteral("/build/builder")).exists());

    // Default build directory sanitization.
    BuildProfile named = BuildProfile::create(PackageMode::SelectedCart,
                                              QStringLiteral("12345678-aaaa-bbbb-cccc-1234567890ab"));
    named.name = QStringLiteral("My Cool Game!! ü");
    QCOMPARE(store.defaultBuildDir(named),
             QDir::cleanPath(repo + QStringLiteral("/build/builder/My-Cool-Game-12345678")));
    named.name = QStringLiteral("星の冒険");
    QCOMPARE(store.defaultBuildDir(named),
             QDir::cleanPath(repo + QStringLiteral("/build/builder/profile-12345678")));
    named.name = QStringLiteral("!!!");
    QCOMPARE(store.defaultBuildDir(named),
             QDir::cleanPath(repo + QStringLiteral("/build/builder/profile-12345678")));
    named.id = QStringLiteral("a/b");
    const QString unsafeDir = store.defaultBuildDir(named);
    QCOMPARE(QFileInfo(unsafeDir).fileName().split(QLatin1Char('-')).first(), QStringLiteral("profile"));
    QVERIFY(!QFileInfo(unsafeDir).fileName().contains(QLatin1Char('/')));
    QCOMPARE(unsafeDir, store.defaultBuildDir(named));

    ProfileStore defaultRootStore(repo);
    QCOMPARE(defaultRootStore.profilesRoot(),
             QDir::cleanPath(repo + QStringLiteral("/build/builder/profiles")));
    QVERIFY(defaultRootStore.loadAll().isEmpty());
}

void TestModels::profileStoreLoadAllRemoveAndUniqueId()
{
    QTemporaryDir temp;
    QVERIFY(temp.isValid());
    const QString repo = createRepo(temp.path() + QStringLiteral("/repo"));
    const QString profilesRoot = temp.path() + QStringLiteral("/profiles");
    ProfileStore store(repo, profilesRoot);

    auto makeProfile = [&](const QString& id, const QString& name, const QString& uniqueId) {
        BuildProfile profile = BuildProfile::create(PackageMode::SelectedCart, id);
        profile.name = name;
        profile.cartPath = repo + QStringLiteral("/carts/starfall.p8");
        profile.outputDir = repo + QStringLiteral("/out");
        profile.uniqueId = uniqueId;
        return profile;
    };

    QString error;
    QVERIFY2(store.save(makeProfile(QStringLiteral("p1"), QStringLiteral("One"), QStringLiteral("0xF8C70")), &error), qPrintable(error));
    QVERIFY2(store.save(makeProfile(QStringLiteral("p2"), QStringLiteral("Two"), QStringLiteral("f8c70")), &error), qPrintable(error));
    QVERIFY2(store.save(makeProfile(QStringLiteral("p3"), QStringLiteral("Three"), QStringLiteral("0xF8C75")), &error), qPrintable(error));

    writeBytes(QDir(profilesRoot).filePath(QStringLiteral("broken.json")), QByteArray("not json"));
    writeBytes(QDir(profilesRoot).filePath(QStringLiteral("array.json")), QByteArray("[1,2,3]"));
    writeBytes(QDir(profilesRoot).filePath(QStringLiteral("notes.txt")), QByteArray("ignored"));
    writeBytes(QDir(profilesRoot).filePath(QStringLiteral("legacy-id.json")),
               QByteArray("{\"mode\":\"cart\",\"displayTitle\":\"Legacy\"}"));

    QString listError;
    const QVector<BuildProfile> all = store.loadAll(&listError);
    QCOMPARE(all.size(), 4);
    QVERIFY(!listError.isEmpty());
    QVERIFY(listError.contains(QStringLiteral("broken.json")));
    QVERIFY(listError.contains(QStringLiteral("array.json")));
    QStringList ids;
    for (const BuildProfile& profile : all)
        ids.append(profile.id);
    QVERIFY(ids.contains(QStringLiteral("p1")));
    QVERIFY(ids.contains(QStringLiteral("p2")));
    QVERIFY(ids.contains(QStringLiteral("p3")));
    QVERIFY(ids.contains(QStringLiteral("legacy-id")));

    for (const BuildProfile& profile : all) {
        if (profile.id == QStringLiteral("legacy-id")) {
            QCOMPARE(profile.displayTitle, QStringLiteral("Legacy"));
            QCOMPARE(profile.internalTitle, QStringLiteral("P8VCGame"));
            QCOMPARE(profile.uniqueId, QStringLiteral("0xF8C73"));
            QCOMPARE(profile.cartPath, QDir::cleanPath(repo + QStringLiteral("/carts/starfall.p8")));
        }
    }

    const QVector<BuildProfile> shared = store.profilesWithUniqueId(QStringLiteral("0xF8C70"));
    QCOMPARE(shared.size(), 2);
    const QVector<BuildProfile> sharedLower = store.profilesWithUniqueId(QStringLiteral("f8c70"));
    QCOMPARE(sharedLower.size(), 2);
    const QVector<BuildProfile> sharedExcept = store.profilesWithUniqueId(QStringLiteral("0xF8C70"), QStringLiteral("p1"));
    QCOMPARE(sharedExcept.size(), 1);
    QCOMPARE(sharedExcept.first().id, QStringLiteral("p2"));
    QCOMPARE(store.profilesWithUniqueId(QStringLiteral("0xf8c75")).size(), 1);
    QVERIFY(store.profilesWithUniqueId(QStringLiteral("bogus")).isEmpty());

    error = QStringLiteral("stale");
    auto loaded = store.load(QStringLiteral("p1"), &error);
    QVERIFY(loaded.has_value());
    QVERIFY(error.isEmpty());

    QVERIFY(store.remove(QStringLiteral("p1"), &error));
    QVERIFY(error.isEmpty());
    QVERIFY(!store.load(QStringLiteral("p1")).has_value());
    QVERIFY(!store.remove(QStringLiteral("p1"), &error));
    QVERIFY(!error.isEmpty());
    QVERIFY(!store.remove(QString(), &error));
    QVERIFY(!error.isEmpty());

    // Missing profiles root returns an empty list without an error.
    ProfileStore emptyStore(repo, temp.path() + QStringLiteral("/no-such-root"));
    QString emptyError = QStringLiteral("stale");
    QVERIFY(emptyStore.loadAll(&emptyError).isEmpty());
    QVERIFY(emptyError.isEmpty());

    // create + save preserves mode defaults and timestamps.
    BuildProfile timestamped = makeProfile(QStringLiteral("p4"), QStringLiteral("Four"), QStringLiteral("0xF8C76"));
    timestamped.createdAt = QStringLiteral("2021-02-03T04:05:06.000Z");
    QVERIFY(store.save(timestamped, &error));
    auto loadedTimestamped = store.load(QStringLiteral("p4"), &error);
    QVERIFY(loadedTimestamped.has_value());
    QCOMPARE(loadedTimestamped->createdAt, QStringLiteral("2021-02-03T04:05:06.000Z"));
    QVERIFY(!loadedTimestamped->updatedAt.isEmpty());
    QVERIFY(loadedTimestamped->updatedAt != timestamped.createdAt);
}

void TestModels::artifactExporterSuggestedNames()
{
    BuildProfile profile = BuildProfile::create(PackageMode::SelectedCart, QStringLiteral("p"));
    profile.displayTitle = QStringLiteral("Celeste");
    QCOMPARE(ArtifactExporter::suggestedFileName(profile, QStringLiteral("cia")),
             QStringLiteral("Celeste.cia"));
    QCOMPARE(ArtifactExporter::suggestedFileName(profile, QStringLiteral(".3dsx")),
             QStringLiteral("Celeste.3dsx"));
    profile.displayTitle = QStringLiteral("My Game");
    QCOMPARE(ArtifactExporter::suggestedFileName(profile, QStringLiteral(".cia")),
             QStringLiteral("My Game.cia"));

    profile.displayTitle = QStringLiteral("A/B\\C:D*E?F\"G<H>I|J\nK");
    const QString sanitized = ArtifactExporter::suggestedFileName(profile, QStringLiteral("cia"));
    QVERIFY(ArtifactExporter::isSafeExportName(sanitized));
    QVERIFY(sanitized.endsWith(QStringLiteral(".cia")));
    QVERIFY(!sanitized.contains(QLatin1Char('/')));
    QVERIFY(!sanitized.contains(QLatin1Char('\\')));
    QVERIFY(!sanitized.contains(QLatin1Char('\n')));
    QVERIFY(!sanitized.contains(QLatin1Char(':')));

    profile.displayTitle = QStringLiteral("../../etc/passwd");
    const QString traversal = ArtifactExporter::suggestedFileName(profile, QStringLiteral("cia"));
    QVERIFY(ArtifactExporter::isSafeExportName(traversal));
    QVERIFY(!traversal.contains(QStringLiteral("..")));
    QVERIFY(!traversal.contains(QLatin1Char('/')));

    profile.displayTitle = QString();
    QCOMPARE(ArtifactExporter::suggestedFileName(profile, QStringLiteral("cia")),
             QStringLiteral("p8vc-game.cia"));
    profile.displayTitle = QStringLiteral("   ");
    QCOMPARE(ArtifactExporter::suggestedFileName(profile, QStringLiteral(".3dsx")),
             QStringLiteral("p8vc-game.3dsx"));
    profile.displayTitle = QStringLiteral("///");
    QCOMPARE(ArtifactExporter::suggestedFileName(profile, QStringLiteral("cia")),
             QStringLiteral("p8vc-game.cia"));

    profile.displayTitle = QStringLiteral("星の冒険 — Celeste");
    QCOMPARE(ArtifactExporter::suggestedFileName(profile, QStringLiteral("cia")),
             QStringLiteral("星の冒険 — Celeste.cia"));
    QVERIFY(ArtifactExporter::isSafeExportName(QStringLiteral("星の冒険 — Celeste.cia")));

    profile.displayTitle = QString(100, QChar::fromUcs2(0x661F));
    const QString longName = ArtifactExporter::suggestedFileName(profile, QStringLiteral("cia"));
    QVERIFY(ArtifactExporter::isSafeExportName(longName));
    QVERIFY(longName.toUtf8().size() <= 255);
    QVERIFY(longName.endsWith(QStringLiteral(".cia")));

    QVERIFY(ArtifactExporter::isSafeExportName(QStringLiteral("My Game.cia")));
    QVERIFY(ArtifactExporter::isSafeExportName(QStringLiteral("a_b-1.3dsx")));
    QVERIFY(!ArtifactExporter::isSafeExportName(QString()));
    QVERIFY(!ArtifactExporter::isSafeExportName(QStringLiteral(".")));
    QVERIFY(!ArtifactExporter::isSafeExportName(QStringLiteral("..")));
    QVERIFY(!ArtifactExporter::isSafeExportName(QStringLiteral("../x.cia")));
    QVERIFY(!ArtifactExporter::isSafeExportName(QStringLiteral("a/b.cia")));
    QVERIFY(!ArtifactExporter::isSafeExportName(QStringLiteral("a\\b.cia")));
    QVERIFY(!ArtifactExporter::isSafeExportName(QStringLiteral("bad\nname.cia")));
    QVERIFY(!ArtifactExporter::isSafeExportName(QStringLiteral("bad:name.cia")));
    QVERIFY(!ArtifactExporter::isSafeExportName(QStringLiteral("bad*name.cia")));
    QVERIFY(!ArtifactExporter::isSafeExportName(QStringLiteral("/abs.cia")));
    QVERIFY(!ArtifactExporter::isSafeExportName(QStringLiteral("trailing.cia.")));
    QVERIFY(!ArtifactExporter::isSafeExportName(QStringLiteral(" leading.cia")));
}

void TestModels::artifactExporterSuccessAndOverwrite()
{
    QTemporaryDir temp;
    QVERIFY(temp.isValid());
    const QString sourceDir = temp.path() + QStringLiteral("/sources");
    const QString ciaSource = sourceDir + QStringLiteral("/p8vc-game.cia");
    const QString dsxSource = sourceDir + QStringLiteral("/p8vc-game.3dsx");
    const QByteArray ciaBytes("CIA payload bytes 12345");
    const QByteArray dsxBytes("3DSX payload bytes with more data 67890");
    QVERIFY(writeBytes(ciaSource, ciaBytes));
    QVERIFY(writeBytes(dsxSource, dsxBytes));

    BuildProfile profile = BuildProfile::create(PackageMode::SelectedCart, QStringLiteral("p"));
    profile.displayTitle = QStringLiteral("My Game");
    const QString outputDir = temp.path() + QStringLiteral("/My Output ü #1");
    QVector<PackagedArtifact> artifacts = {
        PackagedArtifact{ QStringLiteral("cia"), ciaSource,
                          ArtifactExporter::suggestedFileName(profile, QStringLiteral("cia")) },
        PackagedArtifact{ QStringLiteral("3dsx"), dsxSource,
                          ArtifactExporter::suggestedFileName(profile, QStringLiteral("3dsx")) },
    };

    ExportResult result = ArtifactExporter::exportArtifacts(artifacts, outputDir, false);
    QVERIFY2(result.ok, qPrintable(result.error));
    QVERIFY(!result.requiresOverwrite);
    QVERIFY(result.error.isEmpty());
    QCOMPARE(result.artifacts.size(), 2);
    QCOMPARE(result.artifacts.at(0).kind, QStringLiteral("cia"));
    QCOMPARE(result.artifacts.at(0).sourcePath, QDir::cleanPath(ciaSource));
    QCOMPARE(result.artifacts.at(0).outputPath,
             QDir::cleanPath(QDir(outputDir).filePath(QStringLiteral("My Game.cia"))));
    QCOMPARE(result.artifacts.at(0).size, static_cast<qint64>(ciaBytes.size()));
    QCOMPARE(result.artifacts.at(1).outputPath,
             QDir::cleanPath(QDir(outputDir).filePath(QStringLiteral("My Game.3dsx"))));
    QCOMPARE(readBytes(result.artifacts.at(0).outputPath), ciaBytes);
    QCOMPARE(readBytes(result.artifacts.at(1).outputPath), dsxBytes);
    QVERIFY(hiddenTempEntries(outputDir).isEmpty());

    // Existing destination without overwrite: report requiresOverwrite, touch nothing.
    const QByteArray oldCia = readBytes(result.artifacts.at(0).outputPath);
    ExportResult collision = ArtifactExporter::exportArtifacts(artifacts, outputDir, false);
    QVERIFY(!collision.ok);
    QVERIFY(collision.requiresOverwrite);
    QVERIFY(!collision.error.isEmpty());
    QVERIFY(collision.artifacts.isEmpty());
    QCOMPARE(readBytes(QDir(outputDir).filePath(QStringLiteral("My Game.cia"))), oldCia);
    QCOMPARE(readBytes(QDir(outputDir).filePath(QStringLiteral("My Game.3dsx"))), dsxBytes);
    QVERIFY(hiddenTempEntries(outputDir).isEmpty());

    // Overwrite allowed: replace contents atomically.
    const QByteArray newCia("new CIA content");
    const QByteArray newDsx("new 3DSX content");
    QVERIFY(writeBytes(ciaSource, newCia));
    QVERIFY(writeBytes(dsxSource, newDsx));
    ExportResult overwrite = ArtifactExporter::exportArtifacts(artifacts, outputDir, true);
    QVERIFY2(overwrite.ok, qPrintable(overwrite.error));
    QVERIFY(!overwrite.requiresOverwrite);
    QCOMPARE(readBytes(overwrite.artifacts.at(0).outputPath), newCia);
    QCOMPARE(readBytes(overwrite.artifacts.at(1).outputPath), newDsx);
    QCOMPARE(overwrite.artifacts.at(0).size, static_cast<qint64>(newCia.size()));
    QVERIFY(hiddenTempEntries(outputDir).isEmpty());

    // Empty/invalid inputs.
    QVERIFY(!ArtifactExporter::exportArtifacts({}, outputDir, false).ok);
    QVERIFY(!ArtifactExporter::exportArtifacts(artifacts, QString(), false).ok);
    writeBytes(temp.path() + QStringLiteral("/out-file"), QByteArray("x"));
    QVERIFY(!ArtifactExporter::exportArtifacts(artifacts, temp.path() + QStringLiteral("/out-file"), false).ok);

    const QString untouchedDir = temp.path() + QStringLiteral("/untouched-out");
    QVector<PackagedArtifact> missingSource = {
        PackagedArtifact{ QStringLiteral("cia"), temp.path() + QStringLiteral("/missing.cia"),
                          QStringLiteral("Missing.cia") },
    };
    const ExportResult missing = ArtifactExporter::exportArtifacts(missingSource, untouchedDir, false);
    QVERIFY(!missing.ok);
    QVERIFY(!QFileInfo::exists(untouchedDir));

    const QString emptySource = temp.path() + QStringLiteral("/empty.cia");
    QVERIFY(writeBytes(emptySource, QByteArray()));
    const ExportResult empty = ArtifactExporter::exportArtifacts(
        { PackagedArtifact{ QStringLiteral("cia"), emptySource, QStringLiteral("Empty.cia") } },
        untouchedDir, false);
    QVERIFY(!empty.ok);
    QVERIFY(!QFileInfo::exists(untouchedDir));

    const ExportResult duplicates = ArtifactExporter::exportArtifacts(
        { PackagedArtifact{ QStringLiteral("cia"), ciaSource, QStringLiteral("Same.cia") },
          PackagedArtifact{ QStringLiteral("cia"), ciaSource, QStringLiteral("Same.cia") } },
        untouchedDir, false);
    QVERIFY(!duplicates.ok);
    QVERIFY(!QFileInfo::exists(untouchedDir));
}

void TestModels::artifactExporterPreservationAndFailure()
{
    QTemporaryDir temp;
    QVERIFY(temp.isValid());
    const QString sourceDir = temp.path() + QStringLiteral("/sources");
    const QString ciaSource = sourceDir + QStringLiteral("/new.cia");
    const QString dsxSource = sourceDir + QStringLiteral("/new.3dsx");
    QVERIFY(writeBytes(ciaSource, QByteArray("replacement cia data")));
    QVERIFY(writeBytes(dsxSource, QByteArray("replacement 3dsx data")));

    const QString outputDir = temp.path() + QStringLiteral("/exports with spaces ü");
    const QString existingCia = outputDir + QStringLiteral("/My Game.cia");
    const QString existingDsx = outputDir + QStringLiteral("/My Game.3dsx");
    QVERIFY(writeBytes(existingCia, QByteArray("original cia")));
    QVERIFY(writeBytes(existingDsx, QByteArray("original 3dsx")));

    const QVector<PackagedArtifact> validArtifacts = {
        PackagedArtifact{ QStringLiteral("cia"), ciaSource, QStringLiteral("My Game.cia") },
        PackagedArtifact{ QStringLiteral("3dsx"), dsxSource, QStringLiteral("My Game.3dsx") },
    };

    // A missing or empty second source fails before modifying existing exports.
    {
        const QVector<PackagedArtifact> bad = {
            validArtifacts.at(0),
            PackagedArtifact{ QStringLiteral("3dsx"), sourceDir + QStringLiteral("/missing.3dsx"),
                              QStringLiteral("My Game.3dsx") },
        };
        const ExportResult result = ArtifactExporter::exportArtifacts(bad, outputDir, true);
        QVERIFY(!result.ok);
        QVERIFY(!result.error.isEmpty());
        QCOMPARE(readBytes(existingCia), QByteArray("original cia"));
        QCOMPARE(readBytes(existingDsx), QByteArray("original 3dsx"));
        QVERIFY(hiddenTempEntries(outputDir).isEmpty());
    }
    {
        const QString emptySource = sourceDir + QStringLiteral("/empty.3dsx");
        QVERIFY(writeBytes(emptySource, QByteArray()));
        const QVector<PackagedArtifact> bad = {
            validArtifacts.at(0),
            PackagedArtifact{ QStringLiteral("3dsx"), emptySource, QStringLiteral("My Game.3dsx") },
        };
        const ExportResult result = ArtifactExporter::exportArtifacts(bad, outputDir, true);
        QVERIFY(!result.ok);
        QCOMPARE(readBytes(existingCia), QByteArray("original cia"));
        QCOMPARE(readBytes(existingDsx), QByteArray("original 3dsx"));
        QVERIFY(hiddenTempEntries(outputDir).isEmpty());
    }

    // A destination that is a directory fails without touching the other export.
    {
        // Move the existing 3dsx out of the way and put a directory in its place.
        QVERIFY(QFile::remove(existingDsx));
        QDir().mkpath(existingDsx);
        const ExportResult result = ArtifactExporter::exportArtifacts(validArtifacts, outputDir, true);
        QVERIFY(!result.ok);
        QVERIFY(result.error.contains(QStringLiteral("directory")));
        QCOMPARE(readBytes(existingCia), QByteArray("original cia"));
        QVERIFY(QFileInfo(existingDsx).isDir());
        QVERIFY(hiddenTempEntries(outputDir).isEmpty());
        QDir().rmdir(existingDsx);
        QVERIFY(writeBytes(existingDsx, QByteArray("original 3dsx")));
    }

    // Duplicate target names also preserve existing files.
    {
        const QVector<PackagedArtifact> duplicates = {
            validArtifacts.at(0),
            PackagedArtifact{ QStringLiteral("cia"), ciaSource, QStringLiteral("My Game.cia") },
        };
        const ExportResult result = ArtifactExporter::exportArtifacts(duplicates, outputDir, true);
        QVERIFY(!result.ok);
        QCOMPARE(readBytes(existingCia), QByteArray("original cia"));
        QCOMPARE(readBytes(existingDsx), QByteArray("original 3dsx"));
        QVERIFY(hiddenTempEntries(outputDir).isEmpty());
    }

    // Overwrite succeeds and cleans up backups.
    {
        const ExportResult result = ArtifactExporter::exportArtifacts(validArtifacts, outputDir, true);
        QVERIFY2(result.ok, qPrintable(result.error));
        QCOMPARE(readBytes(existingCia), QByteArray("replacement cia data"));
        QCOMPARE(readBytes(existingDsx), QByteArray("replacement 3dsx data"));
        QVERIFY(hiddenTempEntries(outputDir).isEmpty());
    }

    // Traversal-style file names are sanitized inside the output directory.
    {
        const QString safeOut = temp.path() + QStringLiteral("/safe-out");
        const QVector<PackagedArtifact> malicious = {
            PackagedArtifact{ QStringLiteral("cia"), ciaSource, QStringLiteral("../../escape.cia") },
            PackagedArtifact{ QStringLiteral("3dsx"), dsxSource, QStringLiteral("sub/dir/other.3dsx") },
        };
        const ExportResult result = ArtifactExporter::exportArtifacts(malicious, safeOut, false);
        QVERIFY2(result.ok, qPrintable(result.error));
        QCOMPARE(result.artifacts.size(), 2);
        for (const ExportedArtifact& artifact : result.artifacts) {
            QCOMPARE(QFileInfo(artifact.outputPath).absolutePath(), QDir::cleanPath(safeOut));
            QVERIFY(ArtifactExporter::isSafeExportName(QFileInfo(artifact.outputPath).fileName()));
            QVERIFY(QFileInfo::exists(artifact.outputPath));
        }
        QVERIFY(QFileInfo::exists(safeOut + QStringLiteral("/escape.cia")));
        QVERIFY(QFileInfo::exists(safeOut + QStringLiteral("/other.3dsx")));
        QVERIFY(!QFileInfo::exists(temp.path() + QStringLiteral("/escape.cia")));
        QVERIFY(hiddenTempEntries(safeOut).isEmpty());
    }

    // Unicode display title produces a Unicode export file that round-trips.
    {
        BuildProfile profile = BuildProfile::create(PackageMode::SelectedCart, QStringLiteral("u"));
        profile.displayTitle = QStringLiteral("星の冒険 — Celeste");
        const QString fileName = ArtifactExporter::suggestedFileName(profile, QStringLiteral("cia"));
        const QString unicodeOut = temp.path() + QStringLiteral("/输出目录");
        const QVector<PackagedArtifact> unicodeArtifacts = {
            PackagedArtifact{ QStringLiteral("cia"), ciaSource, fileName },
        };
        const ExportResult result = ArtifactExporter::exportArtifacts(unicodeArtifacts, unicodeOut, false);
        QVERIFY2(result.ok, qPrintable(result.error));
        QCOMPARE(result.artifacts.size(), 1);
        QCOMPARE(result.artifacts.first().outputPath, QDir::cleanPath(QDir(unicodeOut).filePath(fileName)));
        QCOMPARE(readBytes(result.artifacts.first().outputPath), QByteArray("replacement cia data"));
        QVERIFY(QFileInfo::exists(unicodeOut + QStringLiteral("/星の冒険 — Celeste.cia")));
        QVERIFY(hiddenTempEntries(unicodeOut).isEmpty());
    }
}

QTEST_GUILESS_MAIN(TestModels)
#include "test_models.moc"
