#include "src/base/models/QvSettingsObject.hpp"
#include "src/components/latency/BandwidthReport.hpp"
#include "src/components/latency/LatencyReport.hpp"
#include "src/ui/widgets/common/LatencyDisplay.hpp"

#include <QJsonDocument>
#include <QJsonObject>

#define CATCH_CONFIG_MAIN
#include "catch.hpp"

using qxray::components::latency::LatencyReport;
using qxray::components::latency::LatencySample;
using qxray::components::latency::BandwidthReport;

namespace
{
    LatencySample sample(int ttfbMs, int totalMs, bool ok = true)
    {
        LatencySample value;
        value.ok = ok;
        value.ttfbMs = ttfbMs;
        value.totalMs = totalMs;
        value.error = ok ? QString() : QStringLiteral("timeout after 1000 ms");
        value.errorClass = ok ? QString() : QStringLiteral("timeout");
        return value;
    }
} // namespace

TEST_CASE("Latency reports aggregate successful samples and keep failures visible", "[LatencyReport]")
{
    LatencyReport report;
    report.method = QStringLiteral("realping");
    report.scope = QStringLiteral("proxy");
    report.transport = QStringLiteral("hysteria");
    report.url = QStringLiteral("https://example.com/");
    report.routeVerified = true;
    report.samples = { sample(100, 120), sample(200, 230), sample(-1, 1000, false), sample(500, 550) };
    report.samples[0].dnsMs = 10;
    report.samples[0].connectMs = 20;
    report.samples[0].tlsMs = 30;
    report.samples[1].dnsMs = 30;
    report.samples[1].connectMs = 40;
    report.samples[1].tlsMs = 50;
    report.samples[3].dnsMs = 50;
    report.samples[3].connectMs = 60;
    report.samples[3].tlsMs = 70;
    LatencyReport::Finalize(report);

    CHECK(report.total == 4);
    CHECK(report.success == 3);
    CHECK(report.failed == 1);
    CHECK(report.lossPercent == 25.0);
    CHECK(report.avg == 267);
    CHECK(report.median == 200);
    CHECK(report.p95 == 500);
    CHECK(report.best == 100);
    CHECK(report.worst == 500);
    CHECK(report.coldMs == 100);
    CHECK(report.warmAvgMs == 350);
    CHECK(report.jitter == 200);
    CHECK(report.stageDnsMs == 30);
    CHECK(report.stageConnectMs == 40);
    CHECK(report.stageTlsMs == 50);
    CHECK(report.stageTtfbMs == 267);
    CHECK(report.healthScore > 0);
    CHECK(report.healthScore <= 100);
    CHECK(report.tooltipText().contains(QStringLiteral("avg 267 ms")));
    CHECK(report.tooltipText().contains(QStringLiteral("failed 25.0%")));
    CHECK(report.tooltipText().contains(QStringLiteral("route verified")));
}

TEST_CASE("A completely failed latency report has an error class and no fake latency", "[LatencyReport]")
{
    LatencyReport report;
    report.samples = { sample(-1, 1000, false), sample(-1, 1000, false) };
    report.errorClass = QStringLiteral("proxy");
    report.errorMessage = QStringLiteral("temporary core failed to start");
    LatencyReport::Finalize(report);
    CHECK(report.total == 2);
    CHECK(report.success == 0);
    CHECK(report.failed == 2);
    CHECK(report.lossPercent == 100.0);
    CHECK(report.avg == -1);
    CHECK(report.healthScore == 0);
    CHECK(report.errorClass == QStringLiteral("proxy"));
    CHECK(report.tooltipText().contains(QStringLiteral("proxy: temporary core failed to start")));
}

TEST_CASE("Quality sorting uses health scores and keeps unmeasured nodes separate from failures", "[LatencyReport]")
{
    LatencyReport reliable, fast, slower, untested, unsupported, failed;
    reliable.samples = { sample(150, 150), sample(160, 160) };
    fast.samples = { sample(30, 30), sample(-1, 1000, false) };
    slower.samples = { sample(250, 250) };
    failed.samples = { sample(-1, 1000, false) };
    unsupported.errorClass = QStringLiteral("unsupported");
    LatencyReport::Finalize(reliable);
    LatencyReport::Finalize(fast);
    LatencyReport::Finalize(slower);
    LatencyReport::Finalize(failed);
    REQUIRE(reliable.healthScore > fast.healthScore);
    REQUIRE(reliable.healthScore == slower.healthScore);
    CHECK(reliable.qualitySortKey(false) < fast.qualitySortKey(false));
    CHECK(reliable.qualitySortKey(true) > fast.qualitySortKey(true));
    for (bool ascending : { false, true })
    {
        CHECK(reliable.qualitySortKey(ascending) < slower.qualitySortKey(ascending));
        CHECK(slower.qualitySortKey(ascending) < untested.qualitySortKey(ascending));
        CHECK(fast.qualitySortKey(ascending) < untested.qualitySortKey(ascending));
        CHECK(untested.qualitySortKey(ascending) < unsupported.qualitySortKey(ascending));
        CHECK(unsupported.qualitySortKey(ascending) < failed.qualitySortKey(ascending));
    }
    CHECK(LatencyDisplay::details(reliable).contains(QStringLiteral("100/100")));
}

TEST_CASE("Latency reports round-trip through JSON and ConnectionObject", "[LatencyReport][Settings]")
{
    LatencyReport report;
    report.method = QStringLiteral("tcping");
    report.scope = QStringLiteral("proxy");
    report.transport = QStringLiteral("vless");
    report.url = QStringLiteral("https://example.com/");
    report.timestampMs = 1700000000123LL;
    report.routeVerified = true;
    report.samples = { sample(80, 90), sample(-1, 1000, false) };
    LatencyReport::Finalize(report);
    const auto jsonText = QString::fromUtf8(QJsonDocument(report.toJson()).toJson(QJsonDocument::Compact));
    const auto restored = LatencyReport::fromJson(QJsonDocument::fromJson(jsonText.toUtf8()).object());
    CHECK(restored.method == report.method);
    CHECK(restored.scope == report.scope);
    CHECK(restored.transport == report.transport);
    CHECK(restored.url == report.url);
    CHECK(restored.timestampMs == report.timestampMs);
    CHECK(restored.routeVerified == report.routeVerified);
    CHECK(restored.total == 2);
    CHECK(restored.success == 1);
    CHECK(restored.lossPercent == 50.0);
    CHECK(restored.avg == 80);
    REQUIRE(restored.samples.size() == 2);
    CHECK_FALSE(restored.samples[1].ok);
    CHECK(restored.samples[1].errorClass == QStringLiteral("timeout"));

    qxray::base::ConnectionObject connection;
    connection.lastConnected = 1700000000LL;
    connection.latency = 80;
    connection.latencyReportJson = jsonText;
    const auto serialized = connection.toJson();
    const auto loaded = qxray::base::ConnectionObject::fromJson(serialized);
    CHECK(loaded.latency == 80);
    CHECK(loaded.latencyReportJson == jsonText);
    const auto loadedReport = LatencyReport::fromJson(QJsonDocument::fromJson(loaded.latencyReportJson.toUtf8()).object());
    CHECK(loadedReport.avg == 80);
    CHECK(loadedReport.total == 2);
}

TEST_CASE("Latency probe sample count and timeout have safe defaults and persist", "[LatencyReport][Settings]")
{
    qxray::base::config::qxrayConfig_Network network;
    CHECK(network.latencyTestCount == 5);
    CHECK(network.latencyTestingMethod == qxray::base::config::REALPING);
    CHECK(network.latencyConcurrency == 4);
    network.latencyConcurrency = 6;
    network.latencyTestingMethod = qxray::base::config::ICMPING;
    CHECK(network.latencyTestTimeoutMs == 8000);
    network.latencyTestCount = 7;
    network.latencyTestTimeoutMs = 15000;
    const auto serialized = network.toJson();
    const auto loaded = qxray::base::config::qxrayConfig_Network::fromJson(serialized);
    CHECK(loaded.latencyTestCount == 7);
    CHECK(loaded.latencyConcurrency == 6);
    CHECK(loaded.latencyTestingMethod == qxray::base::config::ICMPING);
    CHECK(loaded.latencyTestTimeoutMs == 15000);
    CHECK(network.latencyRealPingTestURL.contains(QStringLiteral("generate_204")));
    CHECK(network.bandwidthDownloadTestURL.contains(QStringLiteral("speed.cloudflare.com")));
    CHECK(network.bandwidthUploadTestURL.contains(QStringLiteral("speed.cloudflare.com")));
    CHECK(network.bandwidthTestDurationSeconds == 8);
    CHECK(network.bandwidthTestTimeoutMs == 30000);
    network.bandwidthDownloadTestURL = QStringLiteral("https://speed.example.test/down");
    network.bandwidthUploadTestURL = QStringLiteral("https://speed.example.test/up");
    network.bandwidthTestDurationSeconds = 12;
    network.bandwidthTestTimeoutMs = 45000;
    const auto networkLoaded = qxray::base::config::qxrayConfig_Network::fromJson(network.toJson());
    CHECK(networkLoaded.bandwidthDownloadTestURL == network.bandwidthDownloadTestURL);
    CHECK(networkLoaded.bandwidthUploadTestURL == network.bandwidthUploadTestURL);
    CHECK(networkLoaded.bandwidthTestDurationSeconds == 12);
    CHECK(networkLoaded.bandwidthTestTimeoutMs == 45000);
}

TEST_CASE("Latency diagnostics cover UDP transports, MTU guidance, health and history trends", "[LatencyReport][Diagnostics]")
{
    CHECK(LatencyReport::isUdpLikeTransport(QStringLiteral("hysteria")));
    CHECK(LatencyReport::isUdpLikeTransport(QStringLiteral("hy2")));
    CHECK(LatencyReport::isUdpLikeTransport(QStringLiteral("vless") + QStringLiteral("/") + QStringLiteral("quic")));
    CHECK_FALSE(LatencyReport::isUdpLikeTransport(QStringLiteral("tcp")));
    CHECK(LatencyReport::recommendedUdpPayload(1500, QStringLiteral("hysteria")) == 1200);
    CHECK(LatencyReport::recommendedUdpPayload(1200, QStringLiteral("hysteria")) == 1152);
    CHECK(LatencyReport::recommendedUdpPayload(1200, QStringLiteral("kcp")) == 1148);
    CHECK(LatencyReport::recommendedUdpPayload(500, QStringLiteral("hysteria")) == 576);
    CHECK(LatencyReport::recommendedUdpPayload(0, QStringLiteral("hysteria")) == 1200);
    CHECK(LatencyReport::recommendedUdpPayload(1500, QStringLiteral("tcp")) == -1);

    LatencyReport report;
    report.method = QStringLiteral("realping");
    report.scope = QStringLiteral("proxy");
    report.transport = QStringLiteral("hysteria2");
    report.localMtu = 1400;
    report.samples = { sample(300, 320), sample(-1, 1000, false) };
    LatencyReport::Finalize(report);
    CHECK(report.lossPercent == 50.0);
    CHECK(report.healthStatus() == QStringLiteral("degraded"));
    CHECK_FALSE(report.diagnosisText().contains(QStringLiteral("packet loss")));
    CHECK(report.unstable());
    CHECK(report.diagnosisText().contains(QStringLiteral("timeout")));
    CHECK(report.diagnosisText().contains(QStringLiteral("Local MTU 1400")));
    CHECK(report.diagnosisText().contains(QStringLiteral("1200")));
    CHECK(report.tooltipText().contains(QStringLiteral("local MTU 1400")));

    const auto json = QJsonDocument(report.toJson()).toJson(QJsonDocument::Compact);
    const auto restored = LatencyReport::fromJson(QJsonDocument::fromJson(json).object());
    CHECK(restored.localMtu == 1400);
    CHECK(restored.healthScore == report.healthScore);
    CHECK(restored.avg == report.avg);

    QList<qxray::components::latency::LatencyHistoryPoint> history;
    for (int value : { 500, 400, 300, 250, 200 })
    {
        LatencyReport pointReport;
        pointReport.method = QStringLiteral("realping");
        pointReport.transport = QStringLiteral("hysteria");
        pointReport.timestampMs = 1700000000000LL + value;
        pointReport.samples = { sample(value, value + 20) };
        LatencyReport::Finalize(pointReport);
        history = qxray::components::latency::LatencyHistory::append(history, pointReport, 3);
    }
    CHECK(history.size() == 3);
    CHECK(history.last().avg == 200);
    const auto historyJson = QJsonDocument(qxray::components::latency::LatencyHistory::toJson(history)).toJson(QJsonDocument::Compact);
    const auto restoredHistory = qxray::components::latency::LatencyHistory::fromJson(QJsonDocument::fromJson(historyJson).array());
    REQUIRE(restoredHistory.size() == 3);
    CHECK(restoredHistory.last().avg == 200);
    const auto trend = qxray::components::latency::LatencyHistory::summarize(restoredHistory);
    CHECK(trend.points == 3);
    CHECK(trend.direction == QStringLiteral("improving"));
    CHECK(trend.latestAvg == 200);
    CHECK(trend.text().contains(QStringLiteral("improving")));

    qxray::base::ConnectionObject connection;
    connection.latencyHistoryJson = QString::fromUtf8(historyJson);
    connection.bandwidthReportJson = QStringLiteral("{}");
    const auto loaded = qxray::base::ConnectionObject::fromJson(connection.toJson());
    CHECK(loaded.latencyHistoryJson == connection.latencyHistoryJson);
    CHECK(loaded.bandwidthReportJson == connection.bandwidthReportJson);
}

TEST_CASE("Median, first attempt and history preserve measurement identity", "[LatencyReport]")
{
    using namespace qxray::components::latency;
    LatencyReport report;
    report.scope = "proxy";
    report.method = "realping";
    report.url = "https://example.test/a";
    report.samples = { sample(680, 690), sample(120, 150), sample(130, 160) };
    LatencyReport::Finalize(report);
    REQUIRE(report.median == 130);
    CHECK(report.avg == 310);
    CHECK(report.coldMs == 680);
    CHECK(report.warmAvgMs == 125);
    CHECK(report.summaryText() == "130 ms");
    CHECK_FALSE(report.unstable());
    auto slow = report;
    slow.median = 800;
    CHECK(report.sortKey(true) < slow.sortKey(true));
    CHECK(report.sortKey(false) > slow.sortKey(false));
    QList<LatencyHistoryPoint> history;
    history = LatencyHistory::append(history, report);
    auto other = report;
    other.scope = "active";
    history = LatencyHistory::append(history, other);
    other = report;
    other.method = "tcping";
    history = LatencyHistory::append(history, other);
    other = report;
    other.url = "https://example.test/b";
    history = LatencyHistory::append(history, other);
    const auto filtered = LatencyHistory::matching(LatencyHistory::fromJson(LatencyHistory::toJson(history)), report);
    REQUIRE(filtered.size() == 1);
    CHECK(LatencyHistory::summarize(filtered).latestAvg == 130);
    report.samples = { sample(-1, 1000, false), sample(5, 10), sample(-1, 1000, false) };
    LatencyReport::Finalize(report);
    CHECK(report.unstable());
    CHECK(report.coldMs == -1);
    CHECK(report.warmAvgMs == 5);
    CHECK(report.median == 5);
    for (bool ascending : { false, true })
    {
        CHECK(slow.sortKey(ascending) < report.sortKey(ascending));
        CHECK(report.sortKey(ascending) < LatencyReport{}.sortKey(ascending));
    }
    CHECK_FALSE(report.tooltipText().contains("warm"));
    report.samples = { sample(-1, 250) }; // Missing TTFB cannot use the transfer duration.
    LatencyReport::Finalize(report);
    CHECK(report.median == -1);
    CHECK(report.failed == 1);
}

TEST_CASE("The latency display keeps the median, pending state and target identity consistent", "[LatencyReport]")
{
    LatencyReport report;
    report.method = "realping";
    report.scope = "proxy";
    report.timestampMs = 1700000000123LL;
    report.url = "https://user:secret@example.test/probe?key=token#fragment";
    report.samples = { sample(-1, 1000, false), sample(15, 17) };
    LatencyReport::Finalize(report);
    CHECK(LatencyDisplay::value(report.median, report).startsWith("15 ms"));
    CHECK(LatencyDisplay::value(report.median, report).contains(QChar(0x26a0)));
    CHECK(LatencyDisplay::value(report.median, report, true).contains(QChar(0x2026)));
    const auto tip = LatencyDisplay::tooltip(report);
    CHECK(tip.contains("TTFB"));
    CHECK(tip.contains("example.test/probe"));
    CHECK_FALSE(tip.contains("secret"));
    CHECK_FALSE(tip.contains("token"));
    CHECK_FALSE(tip.contains("fragment"));
    CHECK_FALSE(tip.contains("First probe"));
    CHECK(LatencyDisplay::value(LATENCY_TEST_VALUE_ERROR, report) == "Timeout");
    CHECK(LatencyDisplay::value(LATENCY_TEST_VALUE_UNSUPPORTED, {}) == "Unsupported");
    CHECK(LatencyDisplay::value(LATENCY_TEST_VALUE_NODATA, {}) == "Not tested");
    CHECK(LatencyDisplay::value(LATENCY_TEST_VALUE_NODATA, {}, true) == "Testing...");
}

TEST_CASE("Bandwidth reports stay separate from latency data and round-trip", "[BandwidthReport]")
{
    BandwidthReport report;
    report.direction = QStringLiteral("download");
    report.url = QStringLiteral("https://speed.example.test/down");
    report.transport = QStringLiteral("hysteria");
    report.timestampMs = 1700000000999LL;
    report.bytes = 50 * 1024 * 1024;
    report.durationMs = 4000;
    report.mbps = 104.8576;
    report.ok = true;
    report.routeVerified = true;
    const auto restored = BandwidthReport::fromJson(report.toJson());
    CHECK(restored.direction == report.direction);
    CHECK(restored.bytes == report.bytes);
    CHECK(restored.durationMs == report.durationMs);
    CHECK(restored.mbps == report.mbps);
    CHECK(restored.ok);
    CHECK(restored.routeVerified);
    CHECK(restored.summaryText().contains(QStringLiteral("Mbps")));
    CHECK(restored.summaryText().contains(QStringLiteral("MB")));

    BandwidthReport failed;
    failed.direction = QStringLiteral("upload");
    failed.errorClass = QStringLiteral("timeout");
    failed.errorMessage = QStringLiteral("timed out");
    CHECK_FALSE(failed.ok);
    CHECK(failed.summaryText().contains(QStringLiteral("failed")));
    CHECK(failed.summaryText().contains(QStringLiteral("timed out")));
}
