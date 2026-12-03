// Copyright (c) 2025 EngineWire Contributors

#include "ManifoldConvert.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <numeric>
#include <unordered_map>

namespace ewspatial
{
namespace detail
{
double Now()
{
    return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

const char* ErrorCode(manifold::Manifold::Error e)
{
    using manifold::Manifold;
    switch (e)
    {
    case Manifold::Error::NoError: return "";
    case Manifold::Error::NonFiniteVertex: return "NON_FINITE_VERTEX";
    case Manifold::Error::NotManifold: return "NOT_MANIFOLD";
    case Manifold::Error::VertexOutOfBounds: return "VERTEX_OUT_OF_BOUNDS";
    case Manifold::Error::PropertiesWrongLength: return "PROPERTIES_WRONG_LENGTH";
    case Manifold::Error::MissingPositionProperties: return "MISSING_POSITION_PROPERTIES";
    case Manifold::Error::MergeVectorsDifferentLengths: return "MERGE_VECTORS_DIFFERENT_LENGTHS";
    case Manifold::Error::MergeIndexOutOfBounds: return "MERGE_INDEX_OUT_OF_BOUNDS";
    case Manifold::Error::TransformWrongLength: return "TRANSFORM_WRONG_LENGTH";
    case Manifold::Error::RunIndexWrongLength: return "RUN_INDEX_WRONG_LENGTH";
    case Manifold::Error::FaceIDWrongLength: return "FACE_ID_WRONG_LENGTH";
    case Manifold::Error::InvalidConstruction: return "INVALID_CONSTRUCTION";
    case Manifold::Error::ResultTooLarge: return "RESULT_TOO_LARGE";
    case Manifold::Error::InvalidTangents: return "INVALID_TANGENTS";
    case Manifold::Error::Cancelled: return "CANCELLED";
    }
    return "UNKNOWN";
}

const char* ErrorText(manifold::Manifold::Error e)
{
    using manifold::Manifold;
    switch (e)
    {
    case Manifold::Error::NotManifold:
        return "the mesh is not a closed oriented manifold: some edge has a hole on one side, three or more faces, or "
               "two faces that disagree on which side is out";
    case Manifold::Error::NonFiniteVertex: return "a vertex position is not a finite number";
    case Manifold::Error::ResultTooLarge: return "the result would be larger than Manifold can index";
    default: return "Manifold refused the mesh";
    }
}

/** Mesh to MeshGL64: one property vertex per distinct (position, corner attributes); runs per group. */
manifold::MeshGL64 ToMeshGL(const AttributedMesh& mesh, int32_t operand, std::map<uint32_t, RunSource>& sources)
{
    manifold::MeshGL64 gl;
    const int n = mesh.numCornerProps;
    gl.numProp = static_cast<uint64_t>(3 + n);
    const size_t numTris = mesh.NumTris();

    // Triangles ordered by group, then by whether they close an opening; each (group, closure) one run.
    std::vector<size_t> order(numTris);
    std::iota(order.begin(), order.end(), 0);
    auto runKey = [&mesh](size_t t) { return std::make_pair(mesh.Group(t), mesh.Closure(t)); };
    std::stable_sort(order.begin(), order.end(), [&](size_t a, size_t b) { return runKey(a) < runKey(b); });
    size_t numRuns = 0;
    for (size_t i = 0; i < order.size(); ++i)
        if (i == 0 || runKey(order[i]) != runKey(order[i - 1])) ++numRuns;
    const uint32_t baseID = manifold::Manifold::ReserveIDs(static_cast<uint32_t>(std::max<size_t>(1, numRuns)));

    struct Hash
    {
        size_t operator()(const std::pair<int32_t, std::vector<double>>& k) const
        {
            size_t h = std::hash<int32_t>()(k.first);
            for (double d : k.second) h = h * 1000003u ^ std::hash<double>()(d);
            return h;
        }
    };
    std::unordered_map<std::pair<int32_t, std::vector<double>>, uint64_t, Hash> propVert;
    std::vector<int64_t> canonicalOfPos(mesh.positions.size(), -1);
    std::vector<double> corner(static_cast<size_t>(n));
    std::pair<int32_t, bool> currentRun{0, false};
    bool first = true;
    for (size_t oi = 0; oi < order.size(); ++oi)
    {
        const size_t t = order[oi];
        if (first || runKey(t) != currentRun)
        {
            currentRun = runKey(t);
            const uint32_t id = baseID + static_cast<uint32_t>(gl.runOriginalID.size());
            gl.runIndex.push_back(static_cast<uint64_t>(oi * 3));
            gl.runOriginalID.push_back(id);
            sources[id] = RunSource{operand, currentRun.first, currentRun.second};
            first = false;
        }
        for (int c = 0; c < 3; ++c)
        {
            const int32_t p = mesh.indices[t * 3 + c];
            for (int k = 0; k < n; ++k) corner[k] = mesh.cornerProps[(t * 3 + c) * n + k];
            auto key = std::make_pair(p, corner);
            auto it = propVert.find(key);
            uint64_t v;
            if (it == propVert.end())
            {
                v = gl.vertProperties.size() / gl.numProp;
                const Vec3& pos = mesh.positions[p];
                gl.vertProperties.push_back(pos.x);
                gl.vertProperties.push_back(pos.y);
                gl.vertProperties.push_back(pos.z);
                for (int k = 0; k < n; ++k) gl.vertProperties.push_back(corner[k]);
                propVert.emplace(std::move(key), v);
                if (canonicalOfPos[p] < 0) canonicalOfPos[p] = static_cast<int64_t>(v);
                else
                {
                    gl.mergeFromVert.push_back(v);
                    gl.mergeToVert.push_back(static_cast<uint64_t>(canonicalOfPos[p]));
                }
            }
            else v = it->second;
            gl.triVerts.push_back(v);
        }
    }
    gl.runIndex.push_back(static_cast<uint64_t>(numTris * 3));
    // Vertices split only by their attributes (a UV seam) are one vertex already; positions a mesh repeats along an
    // open edge (an exporter that split every face) are merged where they coincide, as Manifold expects.
    gl.Merge();
    if (mesh.normalProp == 0 && n >= 3) gl.runFlags.assign(gl.runOriginalID.size(), static_cast<uint8_t>(2));
    return gl;
}

/** MeshGL64 back to a mesh: property vertices joined by the merge vectors into positions, runs into groups. */
void FromMeshGL(const manifold::MeshGL64& gl, int numCornerProps, int normalProp, const std::map<uint32_t, RunSource>& sources,
                AttributedMesh& out, std::vector<int32_t>& triOperand)
{
    out = AttributedMesh();
    out.numCornerProps = numCornerProps;
    out.normalProp = normalProp;
    triOperand.clear();
    const size_t numProp = static_cast<size_t>(gl.numProp);
    const size_t numVert = numProp ? gl.vertProperties.size() / numProp : 0;
    std::vector<uint64_t> canon(numVert);
    std::iota(canon.begin(), canon.end(), 0);
    for (size_t i = 0; i < gl.mergeFromVert.size() && i < gl.mergeToVert.size(); ++i)
        if (gl.mergeFromVert[i] < numVert && gl.mergeToVert[i] < numVert) canon[gl.mergeFromVert[i]] = gl.mergeToVert[i];
    std::vector<int32_t> posOf(numVert, -1);
    for (size_t v = 0; v < numVert; ++v)
    {
        const uint64_t c = canon[v];
        if (posOf[c] < 0)
        {
            posOf[c] = static_cast<int32_t>(out.positions.size());
            out.positions.push_back({gl.vertProperties[c * numProp], gl.vertProperties[c * numProp + 1], gl.vertProperties[c * numProp + 2]});
        }
        posOf[v] = posOf[c];
    }
    const size_t numTris = gl.triVerts.size() / 3;
    out.indices.resize(numTris * 3);
    out.triGroup.assign(numTris, 0);
    out.triClosure.assign(numTris, 0);
    triOperand.assign(numTris, -1);
    out.cornerProps.assign(numTris * 3 * static_cast<size_t>(numCornerProps), 0.0);
    const size_t runs = gl.runOriginalID.size();
    for (size_t r = 0; r < runs; ++r)
    {
        auto it = sources.find(gl.runOriginalID[r]);
        const int32_t group = it == sources.end() ? 0 : it->second.group;
        const int32_t operand = it == sources.end() ? -1 : it->second.operand;
        const char closure = it != sources.end() && it->second.closure ? 1 : 0;
        const size_t begin = r < gl.runIndex.size() ? static_cast<size_t>(gl.runIndex[r]) / 3 : numTris;
        const size_t end = r + 1 < gl.runIndex.size() ? static_cast<size_t>(gl.runIndex[r + 1]) / 3 : numTris;
        for (size_t t = begin; t < end && t < numTris; ++t)
        {
            out.triGroup[t] = group;
            out.triClosure[t] = closure;
            triOperand[t] = operand;
        }
    }
    const size_t extra = std::min(numProp > 3 ? numProp - 3 : 0, static_cast<size_t>(numCornerProps));
    for (size_t t = 0; t < numTris; ++t)
        for (int c = 0; c < 3; ++c)
        {
            const uint64_t v = gl.triVerts[t * 3 + c];
            out.indices[t * 3 + c] = posOf[v];
            for (size_t k = 0; k < extra; ++k)
                out.cornerProps[(t * 3 + c) * numCornerProps + k] = gl.vertProperties[v * numProp + 3 + k];
            if (normalProp >= 0 && normalProp + 3 <= numCornerProps)
            {
                double* nrm = &out.cornerProps[(t * 3 + c) * numCornerProps + normalProp];
                const double len = std::sqrt(nrm[0] * nrm[0] + nrm[1] * nrm[1] + nrm[2] * nrm[2]);
                if (len > 0.0) { nrm[0] /= len; nrm[1] /= len; nrm[2] /= len; }
            }
        }
}

size_t CountShells(const AttributedMesh& mesh)
{
    std::vector<int32_t> parent(mesh.positions.size());
    std::iota(parent.begin(), parent.end(), 0);
    auto find = [&](int32_t x) { while (parent[x] != x) x = parent[x] = parent[parent[x]]; return x; };
    for (size_t t = 0; t < mesh.NumTris(); ++t)
        for (int c = 1; c < 3; ++c)
        {
            const int32_t a = find(mesh.indices[t * 3]), b = find(mesh.indices[t * 3 + c]);
            if (a != b) parent[std::max(a, b)] = std::min(a, b);
        }
    std::vector<bool> used(mesh.positions.size(), false);
    for (int32_t i : mesh.indices) used[i] = true;
    size_t shells = 0;
    for (size_t v = 0; v < mesh.positions.size(); ++v)
        if (used[v] && find(static_cast<int32_t>(v)) == static_cast<int32_t>(v)) ++shells;
    return shells;
}

void FillResult(const manifold::Manifold& m, int numCornerProps, int normalProp, const std::map<uint32_t, RunSource>& sources, ManifoldResult& r)
{
    using manifold::Manifold;
    const Manifold::Error status = m.Status();
    if (status != Manifold::Error::NoError)
    {
        r.ok = false;
        r.errorCode = ErrorCode(status);
        r.error = ErrorText(status);
        return;
    }
    FromMeshGL(m.GetMeshGL64(), numCornerProps, normalProp, sources, r.mesh, r.triOperand);
    r.volume = m.Volume();
    r.surfaceArea = m.SurfaceArea();
    r.genus = m.Genus();
    r.shells = CountShells(r.mesh);
    r.ok = true;
}
} // namespace detail
} // namespace ewspatial
