#include "Interpreter.h"

#include "Views.h"

#include "AssetStore.h"
#include "Catalog.h"
#include "Commands.h"
#include "Persistence.h"
#include "ScriptBridge.h"

#include <QCoreApplication>
#include <QEventLoop>

namespace obc::native {

Q_LOGGING_CATEGORY(lcNative, "obc.native")

Interpreter::Interpreter(QObject *parent)
    : QObject(parent)
    , m_rt(std::make_unique<Runtime>())
{
    m_scripts = std::make_unique<ScriptBridge>(*this);
}

Interpreter::~Interpreter()
{
    m_scripts.reset();
}

const Catalog &Interpreter::catalog() const
{
    static const Catalog c;
    return c;
}

void Interpreter::setAssetStore(std::shared_ptr<AssetStore> store)
{
    m_store = std::move(store);
}

Interpreter::Outcome Interpreter::execute(const QString &command, ClientContext &client)
{
    Runtime::currentCommand = command;
    Commands cmd(*this, client);
    return cmd.run(command);
}

Handle Interpreter::cloneScene(Handle source, ClientContext &client, QString *why)
{
    Scene *s = m_rt->scene(source);
    if (!s) {
        if (why)
            *why = QStringLiteral("invalid location");
        return 0;
    }
    Commands cmd(*this, client);
    return persist::clone(cmd, *s, why);
}

int Interpreter::runDirectorActions(ClientContext &client)
{
    Commands cmd(*this, client);
    return cmd.runDirectorActions(m_rt->clock.nsecsElapsed());
}

Reply Interpreter::run(const QString &command, ClientContext &client)
{
    Outcome o = execute(command, client);
    if (!o.async)
        return o.reply;
    Reply out;
    bool done = false;
    o.async([&](Reply r) {
        out = r;
        done = true;
    });
    while (!done)
        QCoreApplication::processEvents(QEventLoop::AllEvents | QEventLoop::WaitForMoreEvents, 50);
    return out;
}

ViewHost *Interpreter::viewHost(int number, ClientContext *client)
{
    m_rt->ensureView(number);
    auto &h = m_hosts[number];
    if (!h)
        h = std::make_unique<NativeViewHost>(*this, number, client);
    else if (client)
        h->setClient(client);
    return h.get();
}

std::shared_ptr<ViewFeed> Interpreter::viewFeed(int number)
{
    return m_rt->ensureView(number).feed;
}

void Interpreter::closeView(int number)
{
    m_hosts.erase(number);
    m_rt->removeView(number);
}

} // namespace obc::native
