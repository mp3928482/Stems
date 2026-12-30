#include "splitrun.h"

#include "separator.h"

QString ModelChoice::model(bool six, const Models &has) const {
    if (!exactly.isEmpty()) {
        const bool there = exactly == Separator::combinedModel() ? has.stemFission && has.roformer
            : exactly == Separator::roformerModel() ? has.roformer
            : exactly == Separator::stemFissionModel(true) || exactly == Separator::stemFissionModel(false) ? has.stemFission
            : (exactly == Separator::model(true) || exactly == Separator::model(false)) && has.demucs;
        return there ? exactly : QString();
    }
    if (usesBoth(six, has))
        return Separator::combinedModel();
    if (usesRoformer(six, has))
        return Separator::roformerModel();
    if (usesStemFission(six, has))
        return Separator::stemFissionModel(fourStems == "v1-large");
    return has.demucs ? Separator::model(six) : QString();
}
