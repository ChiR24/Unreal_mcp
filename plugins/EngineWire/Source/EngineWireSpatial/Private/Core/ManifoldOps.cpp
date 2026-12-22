// Copyright (c) 2025 EngineWire Contributors

#include "ManifoldOps.h"

#include "ManifoldConvert.h"

#include <algorithm>
#include <exception>
#include <new>
#include <map>

namespace ewspatial
{
void DescribeCurrentException(std::string& errorCode, std::string& error)
{
    try
    {
        throw;
    }
    catch (const Stopped&)
    {
        errorCode = "CANCELLED";
        error = "stopped before it finished";
    }
    catch (const std::bad_alloc&)
    {
        errorCode = "OUT_OF_MEMORY";
        error = "out of memory";
    }
    catch (const std::exception& e)
    {
        errorCode = "EXCEPTION";
        error = e.what();
    }
    catch (...)
    {
        errorCode = "EXCEPTION";
        error = "an exception that is not a std::exception";
    }
}

ManifoldResult ValidateManifold(const AttributedMesh& mesh)
{
    using namespace detail;
    ManifoldResult r;
    const double start = Now();
    try
    {
        std::map<uint32_t, RunSource> sources;
        manifold::MeshGL64 gl = ToMeshGL(mesh, 0, sources);
        manifold::Manifold m(gl);
        FillResult(m, mesh.numCornerProps, mesh.normalProp, sources, r);
    }
    catch (...)
    {
        r.ok = false;
        DescribeCurrentException(r.errorCode, r.error);
    }
    r.seconds = Now() - start;
    return r;
}

ManifoldResult Boolean(const std::vector<BoolOperand>& operands, double tolerance)
{
    using manifold::Manifold;
    using namespace detail;
    ManifoldResult r;
    const double start = Now();
    if (operands.empty() || !operands[0].mesh)
    {
        r.errorCode = "INVALID_ARGUMENT";
        r.error = "no operands";
        return r;
    }
    // Operands may carry different numbers of corner attributes (one mesh has a second UV channel, another not): the
    // shorter are padded with zeros at the end, so attributes laid out in the same order line up.
    int numProps = 0;
    for (const BoolOperand& operand : operands)
        if (operand.mesh) numProps = std::max(numProps, operand.mesh->numCornerProps);
    const int normalProp = operands[0].mesh->normalProp;
    std::vector<AttributedMesh> padded(operands.size());
    try
    {
        std::map<uint32_t, RunSource> sources;
        Manifold acc;
        for (size_t i = 0; i < operands.size(); ++i)
        {
            const AttributedMesh* mesh = operands[i].mesh;
            if (!mesh || mesh->normalProp != normalProp)
            {
                r.errorCode = "INVALID_ARGUMENT";
                r.error = "every operand must carry its normal at the same corner attribute";
                r.failedOperand = static_cast<int>(i);
                return r;
            }
            if (mesh->numCornerProps < numProps)
            {
                AttributedMesh& wide = padded[i];
                wide = *mesh;
                wide.numCornerProps = numProps;
                wide.cornerProps.assign(mesh->NumTris() * 3 * static_cast<size_t>(numProps), 0.0);
                for (size_t c = 0; c < mesh->NumTris() * 3; ++c)
                    for (int k = 0; k < mesh->numCornerProps; ++k)
                        wide.cornerProps[c * numProps + k] = mesh->cornerProps[c * mesh->numCornerProps + k];
                mesh = &wide;
            }
            Manifold m(ToMeshGL(*mesh, static_cast<int32_t>(i), sources));
            if (m.Status() != Manifold::Error::NoError)
            {
                r.errorCode = ErrorCode(m.Status());
                r.error = ErrorText(m.Status());
                r.failedOperand = static_cast<int>(i);
                r.seconds = Now() - start;
                return r;
            }
            if (tolerance > 0.0) m = m.SetTolerance(tolerance);
            if (i == 0) acc = m;
            else if (operands[i].op == BoolOp::Union) acc = acc + m;
            else if (operands[i].op == BoolOp::Difference) acc = acc - m;
            else acc = acc ^ m;
        }
        FillResult(acc, numProps, normalProp, sources, r);
    }
    catch (...)
    {
        r.ok = false;
        DescribeCurrentException(r.errorCode, r.error);
    }
    r.seconds = Now() - start;
    return r;
}

ManifoldResult SelfUnion(const AttributedMesh& mesh)
{
    using manifold::Manifold;
    using namespace detail;
    ManifoldResult r;
    const double start = Now();
    try
    {
        std::map<uint32_t, RunSource> sources;
        Manifold m(ToMeshGL(mesh, 0, sources));
        if (m.Status() != Manifold::Error::NoError)
        {
            r.errorCode = ErrorCode(m.Status());
            r.error = ErrorText(m.Status());
            r.failedOperand = 0;
            r.seconds = Now() - start;
            return r;
        }
        const std::vector<Manifold> parts = m.Decompose();
        const Manifold joined = parts.size() > 1 ? Manifold::BatchBoolean(parts, manifold::OpType::Add) : m;
        FillResult(joined, mesh.numCornerProps, mesh.normalProp, sources, r);
    }
    catch (...)
    {
        r.ok = false;
        DescribeCurrentException(r.errorCode, r.error);
    }
    r.seconds = Now() - start;
    return r;
}
} // namespace ewspatial
