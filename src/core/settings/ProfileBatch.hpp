#pragma once

#include <QThreadPool>
#include <atomic>

namespace qxray::core::detail
{
    // Each operation owns a distinct element. The caller participates in
    // large batches and always joins the other workers before publication.
    template<typename Operation>
    bool processProfileBatch(qsizetype count, qsizetype minimum, const Operation &process)
    {
        if (count < minimum)
        {
            for (qsizetype i = 0; i < count; ++i)
                if (!process(i))
                    return false;
            return true;
        }
        std::atomic<qsizetype> cursor{ 0 };
        std::atomic_bool failed{ false };
        const auto worker = [&] {
            while (!failed.load())
            {
                const auto i = cursor.fetch_add(1);
                if (i >= count)
                    break;
                if (!process(i))
                    failed = true;
            }
        };
        QThreadPool pool;
        pool.setMaxThreadCount(3);
        for (int i = 0; i < pool.maxThreadCount(); ++i)
            pool.start(worker);
        worker();
        pool.waitForDone();
        return !failed;
    }
}
