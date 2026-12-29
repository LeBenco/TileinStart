#pragma once
#include "platform.h"
#include <iterator>

namespace tis {
// Local, launchable programs, including those without a Start menu shortcut.
// The user registration takes precedence over the machine registration.
vector<App> registeredPrograms(HANDLE cancel,HKEY user=HKEY_CURRENT_USER,HKEY machine=HKEY_LOCAL_MACHINE);

// Keep the Shell identity and folder when the executable already has a
// shortcut. Query Start only once per program, including registered apps
// that AppsFolder omitted. Ordinary extra shortcuts stay in All apps only.
using ProgramTargets=std::map<wstring,App,Insensitive>;
inline void mergeRegisteredPrograms(vector<App>& pinCandidates,vector<App>& all,const ProgramTargets& targets,
                                    const vector<App>& registered) {
    Ids ids,names;
    std::transform(pinCandidates.begin(),pinCandidates.end(),std::inserter(ids,ids.end()),
                   [](const App& app){return app.id;});
    std::transform(all.begin(),all.end(),std::inserter(names,names.end()),[](const App& app){return app.name;});
    for (const auto& app:registered) {
        const auto known=targets.find(app.link);
        if (known!=targets.end()) {
            if (ids.insert(known->second.id).second) pinCandidates.push_back(known->second);
        } else if (!ids.count(app.link) && !names.count(app.name) && ids.insert(app.id).second) {
            all.push_back(app);
            pinCandidates.push_back(app);
        }
    }
}
}
