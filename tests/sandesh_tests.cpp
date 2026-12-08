#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QProcess>
#include <QRegularExpression>
#include <QStandardPaths>
#include <QRandomGenerator>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QtTest>

#include "backend.h"
#include "call.h"
#include "updater.h"
#include "identity.h"
#include "link.h"
#include "protocol.h"
#include "speedmeter.h"
#include "store.h"
#include "theme.h"
#include "transfer.h"
#include "translator.h"

// A Sandesh install without a window: an identity and a link listening on a
// free loopback port.
struct Node {
    QTemporaryDir dir;
    Identity identity{dir.path()};
    OfferRegistry registry;
    Link *link = nullptr;

    Node() {
        QString error;
        if (!identity.load(&error))
            qFatal("identity: %s", qPrintable(error));
        identity.setName("node", &error);
        link = new Link(identity.tls(), identity.id(), &registry);
        if (!link->listen({0}, &error))
            qFatal("listen: %s", qPrintable(error));
    }
    ~Node() { delete link; }
};

class SandeshTests : public QObject {
    Q_OBJECT

private:
    static void write(const QString &path, const QByteArray &contents) {
        QDir().mkpath(QFileInfo(path).absolutePath());
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write(contents);
    }
    static QByteArray read(const QString &path) {
        QFile file(path);
        return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
    }
    static QByteArray randomBytes(int size) {
        QByteArray data(size, Qt::Uninitialized);
        QRandomGenerator::global()->fillRange(reinterpret_cast<quint32 *>(data.data()), size / 4);
        return data;
    }

    // Runs a download from `from` to `to` and returns {ok, error}.
    static QPair<bool, QString> download(Node &from, Node &to, const QString &offer, const QList<Protocol::Entry> &entries,
                                         const QStringList &targets, const QString &expectedPeer = {}) {
        DownloadWorker::Job job;
        job.offer = offer;
        job.peer = expectedPeer.isEmpty() ? from.identity.id() : expectedPeer;
        job.myName = "receiver";
        job.address = QHostAddress::LocalHost;
        job.port = from.link->port();
        job.entries = entries;
        job.targets = targets;
        job.tls = to.identity.tls();
        DownloadWorker worker(job);
        QSignalSpy finished(&worker, &DownloadWorker::finished);
        worker.start();
        if (finished.isEmpty() && !finished.wait(20000))
            return {false, "timeout"};
        return {finished.first().at(1).toBool(), finished.first().at(2).toString()};
    }

private slots:
    // --- Protocol: nothing a peer sends can write outside the download folder.

    void rejectsUnsafePaths() {
        QVERIFY(Protocol::isSafeRelativePath("Game/data/level1.pak"));
        QVERIFY(!Protocol::isSafeRelativePath("../.bashrc"));
        QVERIFY(!Protocol::isSafeRelativePath("Game/../../etc/passwd"));
        QVERIFY(!Protocol::isSafeRelativePath("/etc/passwd"));
        QVERIFY(!Protocol::isSafeRelativePath("Game//x"));
        QVERIFY(!Protocol::isSafeRelativePath("Game/./x"));
        QVERIFY(!Protocol::isSafeRelativePath(""));
        QVERIFY(!Protocol::isSafeRelativePath(QString("a") + QChar(0) + "b"));
    }

    void rejectsCollidingManifests() {
        QList<Protocol::Entry> entries;
        auto json = [](std::initializer_list<QPair<QString, double>> items) {
            QJsonArray array;
            for (const auto &item : items)
                array.append(QJsonObject{{"p", item.first}, {"s", item.second}});
            return array;
        };
        QVERIFY(Protocol::entriesFromJson(json({{"Game/a.bin", 10}, {"Game/b/c.bin", 0}}), &entries));
        QCOMPARE(entries.size(), 2);
        QVERIFY(!Protocol::entriesFromJson(json({{"a", 1}, {"a/b", 1}}), &entries));   // file and folder
        QVERIFY(!Protocol::entriesFromJson(json({{"a/b", 1}, {"a", 1}}), &entries));
        QVERIFY(!Protocol::entriesFromJson(json({{"a", 1}, {"a", 1}}), &entries));     // duplicate
        QVERIFY(!Protocol::entriesFromJson(json({{"a", -1}}), &entries));
        QVERIFY(!Protocol::entriesFromJson(json({{"a", 1.5}}), &entries));
        QVERIFY(!Protocol::entriesFromJson(json({{"../a", 1}}), &entries));
        QVERIFY(!Protocol::entriesFromJson(QJsonArray(), &entries));
    }

    void cleansNames() {
        QCOMPARE(Protocol::cleanName("  Rahul \n  Verma "), QString("Rahul Verma"));
        QCOMPARE(Protocol::cleanName(QString("a\x01" "b")), QString("ab"));
        QCOMPARE(Protocol::cleanName(QString(50, 'x')).size(), 32);
    }

    void buildsManifestFromFolderAndFiles() {
        QTemporaryDir dir;
        write(dir.filePath("Game/data/level.pak"), "12345");
        write(dir.filePath("Game/readme.txt"), "hi");
        write(dir.filePath("Game/.hidden"), "");
        write(dir.filePath("photo.jpg"), "jpg");
        QFile::link(dir.filePath("photo.jpg"), dir.filePath("Game/link.jpg"));
        QList<Protocol::Entry> entries;
        QStringList sources;
        QString error;
        QVERIFY(Protocol::buildManifest({dir.filePath("Game"), dir.filePath("photo.jpg")}, &entries, &sources, &error));
        QStringList paths;
        for (const auto &entry : entries)
            paths << entry.path;
        // Symlinks are skipped, hidden files are kept, and paths are sorted.
        QCOMPARE(paths, QStringList({"Game/.hidden", "Game/data/level.pak", "Game/readme.txt", "photo.jpg"}));
        QCOMPARE(Protocol::totalSize(entries), qint64(10));
        QCOMPARE(sources.size(), entries.size());
    }

    void plansTargetsWithoutOverwriting() {
        QTemporaryDir dir;
        write(dir.filePath("Game/old.txt"), "mine");
        write(dir.filePath("notes.tar.gz"), "mine");
        const QStringList targets = Protocol::planTargets(dir.path(), {{"Game/a", 1}, {"Game/b/c", 1}, {"notes.tar.gz", 1}});
        QCOMPARE(targets, QStringList({dir.filePath("Game (2)/a"), dir.filePath("Game (2)/b/c"), dir.filePath("notes (2).tar.gz")}));
    }

    void measuresSpeed() {
        SpeedMeter meter;
        QCOMPARE(meter.bytesPerSecond(), 0.0);
        for (int i = 0; i <= 12; ++i)
            meter.sample(i * 250, qint64(i) * 25'000'000);   // 100 MB/s
        QCOMPARE(qRound(meter.bytesPerSecond() / 1e6), 100);
        meter.sample(3250, 300'000'000);                       // a stall pulls it down
        QVERIFY(meter.bytesPerSecond() < 100e6);
    }

    // --- Storage

    void storesChatsAsLogs() {
        QTemporaryDir dir;
        Store store(dir.path());
        const QString peer(64, 'a');
        Message message;
        message.id = "m1";
        message.out = true;
        message.text = "hello";
        message.ts = 1000;
        message.status = "pending";
        QVERIFY(store.appendMessage(peer, message));
        message.id = "m2";
        message.kind = "file";
        message.offer = "o1";
        message.status = "received";
        QVERIFY(store.appendMessage(peer, message));
        QVERIFY(store.appendStatus(peer, "m1", "sent"));
        const auto chat = store.loadChat(peer);
        QCOMPARE(chat.size(), 2);
        QCOMPARE(chat[0].status, QString("sent"));
        QCOMPARE(chat[1].kind, QString("file"));
        QCOMPARE(chat[1].offer, QString("o1"));
        QVERIFY(store.loadChat("../../etc").isEmpty());
    }

    // --- Transfers over real TLS on loopback

    void downloadsAFolderExactly() {
        Node sender, receiver;
        QTemporaryDir source, downloads;
        const QByteArray big = randomBytes(24 * 1024 * 1024), small = randomBytes(4096);
        write(source.filePath("Game/data.bin"), big);
        write(source.filePath("Game/empty"), "");
        write(source.filePath("Game/sub/small.bin"), small);
        QList<Protocol::Entry> entries;
        QStringList sources;
        QString error;
        QVERIFY(Protocol::buildManifest({source.filePath("Game")}, &entries, &sources, &error));
        sender.registry.add("offer", {receiver.identity.id(), entries, sources});
        const QStringList targets = Protocol::planTargets(downloads.path(), entries);

        const auto result = download(sender, receiver, "offer", entries, targets);
        QVERIFY2(result.first, qPrintable(result.second));
        QCOMPARE(read(downloads.filePath("Game/data.bin")), big);
        QCOMPARE(read(downloads.filePath("Game/sub/small.bin")), small);
        QVERIFY(QFile::exists(downloads.filePath("Game/empty")));
        QVERIFY(!QFile::exists(downloads.filePath("Game/data.bin.part")));
    }

    void resumesFromAPartialFile() {
        Node sender, receiver;
        QTemporaryDir source, downloads;
        const QByteArray data = randomBytes(3 * 1024 * 1024);
        write(source.filePath("movie.mkv"), data);
        QList<Protocol::Entry> entries{{"movie.mkv", data.size()}};
        sender.registry.add("offer", {receiver.identity.id(), entries, {source.filePath("movie.mkv")}});
        const QStringList targets{downloads.filePath("movie.mkv")};
        write(targets[0] + ".part", data.left(1234567));

        int index = -1;
        qint64 offset = -1, done = -1;
        DownloadWorker::resumePoint(entries, targets, &index, &offset, &done);
        QCOMPARE(index, 0);
        QCOMPARE(offset, qint64(1234567));

        const auto result = download(sender, receiver, "offer", entries, targets);
        QVERIFY2(result.first, qPrintable(result.second));
        QCOMPARE(read(targets[0]), data);
    }

    void refusesSomeoneTheOfferWasntFor() {
        Node sender, receiver, stranger;
        QTemporaryDir source, downloads;
        write(source.filePath("secret.txt"), "private");
        QList<Protocol::Entry> entries{{"secret.txt", 7}};
        sender.registry.add("offer", {receiver.identity.id(), entries, {source.filePath("secret.txt")}});
        const auto result = download(sender, stranger, "offer", entries, {downloads.filePath("secret.txt")});
        QVERIFY(!result.first);
        QVERIFY(!QFile::exists(downloads.filePath("secret.txt")));
    }

    void refusesAnImpostor() {
        Node sender, receiver;
        QTemporaryDir downloads;
        const auto result = download(sender, receiver, "offer", {{"x", 1}}, {downloads.filePath("x")}, QString(64, 'f'));
        QVERIFY(!result.first);
        QVERIFY(result.second.contains("Someone else"));
    }

    // --- Chat between two whole Backends

    void deliversAndKeepsMessages() {
        QTemporaryDir a, b, downloads;
        auto options = [&](const QString &dir) {
            Backend::Options o;
            o.dataDirectory = dir;
            o.downloadDirectory = downloads.path();
            o.ports = {0};
            o.notifications = false;
            o.discovery = false;
            return o;
        };
        QString bId;
        {
            Backend alice(options(a.path())), bob(options(b.path()));
            QVERIFY(alice.start());
            QVERIFY(bob.start());
            QVERIFY(alice.setName("Alice"));
            QVERIFY(bob.setName("Bob"));
            bId = bob.id();
            alice.meet(bob.id(), "Bob", QHostAddress::LocalHost, bob.port());
            bob.meet(alice.id(), "Alice", QHostAddress::LocalHost, alice.port());
            alice.selectPeer(bob.id());
            alice.sendText("hello bob");
            QTRY_COMPARE(bob.peerModel()->find(alice.id())->unread, 1);
            QCOMPARE(bob.peerModel()->find(alice.id())->lastText, QString("hello bob"));
            auto *messages = qobject_cast<QAbstractItemModel *>(alice.messages());
            QTRY_COMPARE(messages->index(0, 0).data(MessageModel::StatusRole).toString(), QString("sent"));
        }
        // History comes back from disk on the next start.
        Backend again(options(a.path()));
        QVERIFY(again.start());
        QCOMPARE(again.myName(), QString("Alice"));
        again.selectPeer(bId);
        auto *messages = qobject_cast<QAbstractItemModel *>(again.messages());
        QCOMPARE(messages->rowCount(), 1);
        QCOMPARE(messages->index(0, 0).data(MessageModel::TextRole).toString(), QString("hello bob"));
    }

    // --- Blocking and deleting

    void blocksAndDeletes() {
        QTemporaryDir a, b, downloads;
        auto options = [&](const QString &dir) {
            Backend::Options o;
            o.dataDirectory = dir;
            o.downloadDirectory = downloads.path();
            o.ports = {0};
            o.notifications = false;
            o.discovery = false;
            return o;
        };
        Backend alice(options(a.path())), bob(options(b.path()));
        QVERIFY(alice.start() && bob.start());
        QVERIFY(alice.setName("Alice") && bob.setName("Bob"));
        alice.meet(bob.id(), "Bob", QHostAddress::LocalHost, bob.port());
        bob.meet(alice.id(), "Alice", QHostAddress::LocalHost, alice.port());
        auto *bobMessages = qobject_cast<QAbstractItemModel *>(bob.messages());
        auto *aliceMessages = qobject_cast<QAbstractItemModel *>(alice.messages());
        bob.selectPeer(alice.id());

        // Delete for everyone leaves a placeholder on both sides.
        alice.selectPeer(bob.id());
        alice.sendText("oops, wrong chat");
        QTRY_COMPARE(bobMessages->rowCount(), 1);
        QTRY_COMPARE(aliceMessages->index(0, 0).data(MessageModel::StatusRole).toString(), QString("sent"));
        alice.deleteMessage(aliceMessages->index(0, 0).data(MessageModel::IdRole).toString(), true);
        QCOMPARE(aliceMessages->index(0, 0).data(MessageModel::KindRole).toString(), QString("deleted"));
        QTRY_COMPARE(bobMessages->index(0, 0).data(MessageModel::KindRole).toString(), QString("deleted"));
        QCOMPARE(bobMessages->index(0, 0).data(MessageModel::TextRole).toString(), QString());

        // Delete for me only touches my side, and survives a reload.
        bob.sendText("hey");
        QTRY_COMPARE(aliceMessages->rowCount(), 2);
        alice.deleteMessage(aliceMessages->index(0, 0).data(MessageModel::IdRole).toString(), false);
        QCOMPARE(aliceMessages->rowCount(), 1);
        QCOMPARE(bobMessages->rowCount(), 2);
        Store store(a.path());
        QCOMPARE(store.loadChat(bob.id()).size(), 1);
        QCOMPARE(store.loadChat(bob.id()).first().kind, QString("deleted"));

        // Blocked: nothing gets through, and you can't send.
        alice.setBlocked(bob.id(), true);
        QVERIFY(alice.currentBlocked());
        bob.sendText("are you there?");
        QTest::qWait(600);
        QCOMPARE(aliceMessages->rowCount(), 1);
        alice.sendText("can't send this");
        QCOMPARE(aliceMessages->rowCount(), 1);
        alice.setBlocked(bob.id(), false);

        // Deleting the chat for both clears Bob's copy too.
        alice.sendText("let's start over");
        QTRY_COMPARE(bobMessages->index(0, 0).data(MessageModel::TextRole).toString(), QString("let's start over"));
        alice.deleteChat(bob.id(), true);
        QCOMPARE(aliceMessages->rowCount(), 0);
        QTRY_COMPARE(bobMessages->rowCount(), 1);
        QCOMPARE(bobMessages->index(0, 0).data(MessageModel::KindRole).toString(), QString("note"));

        // Both sides see the same safety code.
        QCOMPARE(alice.safetyCode(bob.id()), bob.safetyCode(alice.id()));
        QCOMPARE(alice.safetyCode(bob.id()).size(), 71);
    }

    // --- A group of three

    void groupsDeliverToEveryMember() {
        QTemporaryDir a, b, c, downloads;
        auto options = [&](const QString &dir) {
            Backend::Options o;
            o.dataDirectory = dir;
            o.downloadDirectory = downloads.path();
            o.ports = {0};
            o.notifications = false;
            o.discovery = false;
            return o;
        };
        QString group;
        QString aId;
        {
            Backend alice(options(a.path())), bob(options(b.path())), carol(options(c.path()));
            QVERIFY(alice.start() && bob.start() && carol.start());
            QVERIFY(alice.setName("Alice") && bob.setName("Bob") && carol.setName("Carol"));
            aId = alice.id();
            Backend *all[] = {&alice, &bob, &carol};
            for (Backend *x : all)
                for (Backend *y : all)
                    if (x != y)
                        x->meet(y->id(), y->myName(), QHostAddress::LocalHost, y->port());

            group = alice.createGroup("Trip", {bob.id(), carol.id()});
            QVERIFY(!group.isEmpty());
            QVERIFY(alice.currentIsGroup());
            // The others learn about the group from its first note.
            QTRY_VERIFY(bob.peerModel()->find(group) != nullptr);
            QTRY_VERIFY(carol.peerModel()->find(group) != nullptr);
            QCOMPARE(bob.peerModel()->find(group)->name, QString("Trip"));
            QCOMPARE(carol.peerModel()->find(group)->members.size(), 3);

            alice.sendText("who's driving?");
            QTRY_COMPARE(bob.peerModel()->find(group)->lastText, QString("Alice: who's driving?"));
            QTRY_COMPARE(carol.peerModel()->find(group)->lastText, QString("Alice: who's driving?"));
            auto *messages = qobject_cast<QAbstractItemModel *>(alice.messages());
            QTRY_COMPARE(messages->index(0, 0).data(MessageModel::StatusRole).toString(), QString("sent"));

            // Bob answers to everyone, including Carol.
            bob.selectPeer(group);
            bob.sendText("me");
            QTRY_COMPARE(carol.peerModel()->find(group)->lastText, QString("Bob: me"));
            QTRY_COMPARE(alice.peerModel()->find(group)->lastText, QString("Bob: me"));

            // Carol leaves; the others see it.
            carol.leaveGroup(group);
            QVERIFY(carol.peerModel()->find(group) == nullptr);
            QTRY_COMPARE(alice.peerModel()->find(group)->members.size(), 2);
        }
        // The group and its history come back from disk.
        Backend again(options(a.path()));
        QVERIFY(again.start());
        QVERIFY(again.peerModel()->find(group) != nullptr);
        again.selectPeer(group);
        auto *messages = qobject_cast<QAbstractItemModel *>(again.messages());
        QVERIFY(messages->rowCount() >= 3);
        QCOMPARE(messages->index(0, 0).data(MessageModel::KindRole).toString(), QString("note"));
    }

    // --- Calls: ringing, answering, hanging up

    void callsRingAndHangUp() {
        QTemporaryDir a, b, downloads;
        auto options = [&](const QString &dir) {
            Backend::Options o;
            o.dataDirectory = dir;
            o.downloadDirectory = downloads.path();
            o.ports = {0};
            o.notifications = false;
            o.discovery = false;
            return o;
        };
        Backend alice(options(a.path())), bob(options(b.path()));
        QVERIFY(alice.start() && bob.start());
        QVERIFY(alice.setName("Alice") && bob.setName("Bob"));
        alice.meet(bob.id(), "Bob", QHostAddress::LocalHost, bob.port());
        bob.meet(alice.id(), "Alice", QHostAddress::LocalHost, alice.port());
        Call *aliceCall = alice.callObject(), *bobCall = bob.callObject();

        aliceCall->start(bob.id(), false);
        QCOMPARE(aliceCall->state(), QString("calling"));
        QTRY_COMPARE(bobCall->state(), QString("ringing"));
        QCOMPARE(bobCall->peerName(), QString("Alice"));

        bobCall->accept();
        QTRY_VERIFY(aliceCall->state() == "connecting" || aliceCall->state() == "live");

        // A second caller gets "busy" while the call is on.
        bobCall->hangUp();
        QCOMPARE(bobCall->state(), QString("idle"));
        QTRY_COMPARE(aliceCall->state(), QString("idle"));
    }

    void comparesVersions() {
        QVERIFY(Updater::isNewer("0.2.0", "0.1.0"));
        QVERIFY(Updater::isNewer("v0.10.0", "0.9.2"));
        QVERIFY(!Updater::isNewer("0.1.0", "0.1.0"));
        QVERIFY(!Updater::isNewer("0.1.0", "0.2.0"));
        QVERIFY(!Updater::isNewer("garbage", "0.1.0"));
    }

    // --- Theme and language (from the Omarchy app templates)

    void themeFallsBack() {
        QTemporaryDir dir;
        Theme theme(dir.path());
        QCOMPARE(theme.accent(), QString("#FFD60A"));
        QCOMPARE(theme.accentForeground(), QString("black"));
        QVERIFY(theme.wallpaper().isEmpty());
    }

    void themeReadsPaletteAndWallpaper() {
        QTemporaryDir dir;
        write(dir.path() + "/theme/colors.toml", "mode = \"light\"\naccent = \"#112233\"\nbackground = \"#fafafa\"\nred = \"#ff0000\"\n");
        write(dir.path() + "/theme/backgrounds/wall.png", "png");
        QFile::link(dir.path() + "/theme/backgrounds/wall.png", dir.path() + "/background");
        Theme theme(dir.path());
        QCOMPARE(theme.accent(), QString("#112233"));
        QCOMPARE(theme.accentForeground(), QString("white"));
        QVERIFY(theme.light());
        QCOMPARE(theme.background(), QColor("#fafafa"));
        QCOMPARE(theme.red(), QColor("#ff0000"));
        QVERIFY(theme.wallpaper().endsWith("/theme/backgrounds/wall.png"));
    }

    void themeFollowsHyprlandRounding() {
        QTemporaryDir dir;
        const QString response = dir.filePath("response.json"), command = dir.filePath("hyprctl");
        write(command, "#!/bin/sh\ncat '" + response.toUtf8() + "'\n");
        QVERIFY(QFile::setPermissions(command, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner));
        write(response, "{\"int\":0}");
        Theme theme(dir.path(), nullptr, command);
        QCOMPARE(theme.radius(), 0);
        write(response, "{\"int\":6}");
        QTRY_COMPARE(theme.radius(), 6);
    }

    void translatorFallsBackToEnglish() {
        QTemporaryDir dir;
        Translator translator(dir.path() + "/language", dir.path());
        QCOMPARE(translator.language(), QString("en"));
        QVERIFY(translator.translate("Main", "Save").isNull());
    }

    void translatorPicksPluralForms() {
        QTemporaryDir dir;
        write(dir.path() + "/language", "ru\n");
        write(dir.path() + "/en.json", R"({"%n files": {"one": "%n file", "other": "%n files"}})");
        write(dir.path() + "/ru.json", R"({"%n files": {"one": "%n файл", "few": "%n файла", "many": "%n файлов", "other": "%n файла"}})");
        Translator translator(dir.path() + "/language", dir.path());
        QCOMPARE(translator.translate("Main", "%n files", nullptr, 21), QString("%n файл"));
        QCOMPARE(translator.translate("Main", "%n files", nullptr, 25), QString("%n файлов"));
    }

    // --- Through a relay, with no other way to reach each other

    void reachesThroughRelay() {
        const QString script = QFileInfo(QStringLiteral(__FILE__)).dir().filePath("../relay/sandesh-relay");
        if (QStandardPaths::findExecutable("python3").isEmpty() || QStandardPaths::findExecutable("openssl").isEmpty())
            QSKIP("needs python3 and openssl");
        QTemporaryDir relayData, a, b, downloads;
        const quint16 port = quint16(40000 + QRandomGenerator::global()->bounded(20000));
        QProcess relay;
        relay.start("python3", {script, "--port", QString::number(port), "--data", relayData.path(), "--host", "127.0.0.1"});
        QString output;
        auto link = [&] {
            output += QString::fromUtf8(relay.readAllStandardOutput());
            return QRegularExpression("sandesh://\\S+").match(output).captured();
        };
        QTRY_VERIFY_WITH_TIMEOUT(!link().isEmpty(), 15000);
        for (const QString &dir : {a.path(), b.path()})
            write(dir + "/connections.json", QJsonDocument(QJsonObject{{"lan", false}, {"tailscale", false}, {"relay", true}, {"relayLink", link()}}).toJson());
        auto options = [&](const QString &dir) {
            Backend::Options o;
            o.dataDirectory = dir;
            o.downloadDirectory = downloads.path();
            o.ports = {0};
            o.notifications = false;
            o.discovery = false;
            return o;
        };
        Backend alice(options(a.path())), bob(options(b.path()));
        QVERIFY(alice.start() && bob.start());
        QVERIFY(alice.setName("Alice") && bob.setName("Bob"));
        QTRY_VERIFY_WITH_TIMEOUT(alice.peerModel()->isOnline(bob.id()), 15000);
        alice.selectPeer(bob.id());
        alice.sendText("hello through the relay");
        QTRY_COMPARE_WITH_TIMEOUT(bob.peerModel()->find(alice.id())->unread, 1, 15000);
        QCOMPARE(bob.peerModel()->find(alice.id())->lastText, QString("hello through the relay"));
        relay.kill();
        relay.waitForFinished();
    }
};

QTEST_MAIN(SandeshTests)
#include "sandesh_tests.moc"
