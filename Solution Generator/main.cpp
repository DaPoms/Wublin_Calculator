#include <vector>
#include "wublin.h"
#include <iostream>
#include <map> // for representing wublin map with a coordinate pair system
#include <utility> // for pairs
#include <algorithm>// For find
#include <functional> // For converting bitset into hash
#include <fstream>

#include "json.hpp" // External library for json object model
using json = nlohmann::json;

// https://stackoverflow.com/questions/37007307/fast-hash-function-for-stdvector Resource from user slbie who denotes how to get hash
using Coordinate = std::pair<int, int>; // type alias 

// All imports required for google's CP-SAT
#include "absl/base/log_severity.h"
#include "absl/log/globals.h"
#include "ortools/base/init_google.h"
#include "ortools/base/logging.h"
#include "ortools/sat/cp_model.h"
#include "ortools/sat/cp_model.pb.h"
#include "ortools/sat/cp_model_solver.h"
#include "ortools/util/sorted_interval_list.h"
using namespace operations_research; //this is fine so long as you don't make/use another library that uses objects + methods of the same name.
using namespace operations_research::sat;

/*
    Parameters: std::vector<Coordinate>& v A CP-SAT solver solution, containing the coordinates each monster belongs to.
    Description: Returns a hash value of the provided solution for (mostly) unique solution identification.
*/
size_t calculateLayoutID(std::vector<Coordinate>& v) // Due to bitset, this method only works for the wublin problem. To fix this, just replace the "57" in the bitset size declaration to the number of monsters in the problem
{
    std::bitset<57 * sizeof(int) * 2 * 8> t{}; // This is bad practice (hardcoded for the number of wublins)
    for (int c{ 0 }; c < v.size(); c++)
    {
        std::bitset<sizeof(Coordinate) * 8> b{ (static_cast<unsigned long long>(v[c].first) << 32) | v[c].second };
        for (int i{ 0 }; i < b.size(); i++)
            t[i + (c * sizeof(Coordinate) * 8)] = b[i]; // 4 is size of int in bytes, 8 converts bytes to bits
    }
    return std::hash<decltype(t)>{}(t); // learned that decltype() can be used to get type of a var
}

/*
    Parameters: const Coordinate& coordFromBottomLeft The coordinate that is in (row, column) format in terms of bottom left to be converted to (column, row) format in terms of upper left.
                const std::vector<std::vector<char>>& wublinMapArr The entire 2d representation of the my singing monsters map.
    Description:For solutions generated in terms of the bottom left of the map being index (column, row) = (0,0), 
                    this function adjusts a single coordinate to match (row, column) = (0,0) on the upper left instead (notice the flipping of the row and column location), to follow the format of 2d array traversal.
*/
//converts from coordinates done in terms of the bottom left corner to instead be in terms of the upper left corner, which is the system that arrays + vectors follow
// Bottom left coords are done in terms of column then row, so this also switches back to row, column that arrays utilize
Coordinate graphCoordToArrCoord(const Coordinate& coordFromBottomLeft, const std::vector<std::vector<char>>& wublinMapArr)
{
    int x = coordFromBottomLeft.first;
    int y = coordFromBottomLeft.second;
    return Coordinate((wublinMapArr.size() - 1) - y, x);
} // arrs are row, column

 /*
     Parameters:    std::string wublinName The name of the wublin to be found.
                    const std::vector<Wublin>& wublins The list of all wublins involved with the problem.
     Description:   Returns the index where the passed wublin name is located.
 */
int indexOfWublinName(std::string wublinName, const std::vector<Wublin>& wublins)
{
    for (int i{ 0 }; i < wublins.size(); i++)
        if (wublins[i].getName() == wublinName)
            return i;
    return -1;
}

/*
    Parameters: const std::string& wublinName The name of the wublin who is to be found, including rarity specifier (rare, epic).
    Description: Returns the name of the wublin with it's rarity specifier removed.
*/
std::string extractWublinNameWithoutRarity(const std::string& wublinName)
{
    std::string ans = wublinName;
    int spaceIndex = wublinName.find(' ');
    if (spaceIndex != -1) // entails name is 2 words (For a rare/epic wublin, 1st word is always rarity and 2nd is the actual name of the wublin)
        ans = wublinName.substr(spaceIndex + 1);
    return ans;
}

/*
    Parameters: const std::string& wublinName The name of the wublin including its rarity specifier. Is used to fetch all wublins of equal or higher rarity than this wublin.
                const std::vector<Wublin>& wublinPool The pool of all wublins involved in the problem.
    Description: Returns the indexes of all the higher or equal rarity variants of a passed wublin name (identified by its unique name, such as brump).
*/
std::vector<int> indexesOfAllWublinsRarityAboveOrEqual(const std::string& wublinName, const std::vector<Wublin>& wublinPool)
{
    std::vector<int> wublinIndexes;
    std::string targetName = extractWublinNameWithoutRarity(wublinName);

    int startI{ 0 };
    for (int i{ 0 }; i < wublinPool.size(); i++)
        if (wublinPool[i].getName() == wublinName)
        {
            startI = i;
            break;
        }

    if (wublinPool[startI].getName() != wublinName && wublinName != "None")// Checks for error case of not found
        std::cerr << "The passed wublin " << wublinName << " was not found in the wublinPool.";

    for (int i{ startI }; i < wublinPool.size(); i++)
    {
        std::string ithWublinName = extractWublinNameWithoutRarity(wublinPool[i].getName());
        if (ithWublinName == targetName)
            wublinIndexes.push_back(i);
    }
    return wublinIndexes;
}

/*
    Parameters: const Coordinate& lowerLeft The decision variable, in terms of the lower left placement of the monster/wublin.
                const int size The size of the monster that is being placed.
                const std::map<Coordinate, std::string>& wublinMapCoordPairs The map representation of the my singing monsters island (in my use case, wublin island). Only contains coordinate pairs that the island contains
    Description: Determines if a placement on the my singing monsters island is in bounds (returning true) or out of bounds (returning false).
*/
bool canFit(const Coordinate& lowerLeft, const int size, const std::map<Coordinate, std::string>& wublinMapCoordPairs) 
{ //check 4 corners, if all corners are part of wublinMapCoordPairs, then canFit returns true. 
    //NOTE: This works for the wublin map but might not work for all. A placement over a C shaped grid space could technically satisfy being on all 4 corners while
    // the inbetweens are outside of the grids
    int distFromOtherCorners = size - 1;
    Coordinate upperRight = Coordinate(lowerLeft.first + distFromOtherCorners, lowerLeft.second + distFromOtherCorners);
    Coordinate lowerRight = Coordinate(lowerLeft.first + distFromOtherCorners, lowerLeft.second);
    Coordinate upperLeft = Coordinate(lowerLeft.first, lowerLeft.second + distFromOtherCorners);
    return wublinMapCoordPairs.contains(upperLeft) &&
        wublinMapCoordPairs.contains(upperRight) &&
        wublinMapCoordPairs.contains(lowerLeft) &&
        wublinMapCoordPairs.contains(lowerRight);
}

/*
    Parameters: const Coordinate& lowerLeft The decision variable, in terms of the lower left placement of the monster/wublin.
                const int size The size of the monster that is being placed.
                const std::map<Coordinate, std::string>& wublinMapCoordPairs The map representation of the my singing monsters island (in my use case, wublin island). 
                    Only contains coordinate pairs that the island contains.
    Description: Determines if a placement on the my singing monsters island overlaps with spaces occupied by other monsters, returning true if there is no overlap, false otherwise.
*/
bool isOccupiedSpace(const Coordinate& lowerLeft, const int size, const std::map<Coordinate, std::string>& wublinMapCoordPairs)
{
    int distFromOtherCorners = size - 1;
    Coordinate upperRight = Coordinate(lowerLeft.first + distFromOtherCorners, lowerLeft.second + distFromOtherCorners);
    Coordinate lowerRight = Coordinate(lowerLeft.first + distFromOtherCorners, lowerLeft.second);
    Coordinate upperLeft = Coordinate(lowerLeft.first, lowerLeft.second + distFromOtherCorners);
    return wublinMapCoordPairs.contains(upperLeft) &&
        wublinMapCoordPairs.contains(upperRight) &&
        wublinMapCoordPairs.contains(lowerLeft) &&
        wublinMapCoordPairs.contains(lowerRight);
}

/*
    Parameters: const int size The size of the monster that is being placed.
                const std::map<Coordinate, std::string>& wublinMapCoordPairs The map representation of the my singing monsters island (in my use case, wublin island). 
                    Only contains coordinate pairs that the island contains.
    Description: Returns all the valid placements for a given monster/wublin to be placed, only considering staying within map bounds
*/
std::vector<Coordinate> calcValidPlacements(const int size, const std::map<Coordinate, std::string>& wublinMapCoordPairs)
{
    std::vector<Coordinate> validPlacements;
    for (const auto& [upperLeftCoord, value] : wublinMapCoordPairs)
        if (canFit(upperLeftCoord, size, wublinMapCoordPairs))
            validPlacements.push_back(upperLeftCoord);
    return validPlacements;
}

/*
    Parameters: int i The index of the wublin whose valid placmeents are to be added.
                CpModelBuilder& wublinProblem The CP-SAT model of the wublin problem.
                const std::vector<IntVar>& wublinsXAxis The decision variables for the x axis of each wublin. Index 0 is for the 1st wublin in the wublin pool and so on.
                const std::vector<IntVar>& wublinsYAxis The decision variables for the y axis of each wublin. Index 0 is for the 1st wublin in the wublin pool and so on.
                const std::vector<Wublin>& wublinPool The pool of all wublins involved in the problem.
                const std::vector<Coordinate>& size2ValidPlacements All the valid placements of 2x2 monsters/wublins 
                const std::vector<Coordinate>& size3ValidPlacements All the valid placements of 3x3 monsters/wublins 
                const std::vector<Coordinate>& size4ValidPlacements All the valid placements of 4x4 monsters/wublins 
    Description: Adds all constraints for a single wublin, specifying valid placements based on the monster/wublin's size to prevent making out of bounds placements
*/
void addValidPlacements(int i, CpModelBuilder& wublinProblem, const std::vector<IntVar>& wublinsXAxis, const std::vector<IntVar>& wublinsYAxis,
    const std::vector<Wublin>& wublinPool, const std::vector<Coordinate>& size2ValidPlacements, const std::vector<Coordinate>& size3ValidPlacements,
    const std::vector<Coordinate>& size4ValidPlacements)
{
    auto wublinAllowed = wublinProblem.AddAllowedAssignments({ wublinsXAxis[i], wublinsYAxis[i] });
    if (wublinPool[i].getSize() == 2)
        for (int p{ 0 }; p < size2ValidPlacements.size(); p++)
        {
            Coordinate c = size2ValidPlacements[p];
            wublinAllowed.AddTuple({ c.first, c.second });
        }
    else if (wublinPool[i].getSize() == 3)
        for (int p{ 0 }; p < size3ValidPlacements.size(); p++)
        {
            Coordinate c = size3ValidPlacements[p];
            wublinAllowed.AddTuple({ c.first, c.second });
        }
    else // This else is for size == 4
        for (int p{ 0 }; p < size4ValidPlacements.size(); p++)
        {
            Coordinate c = size4ValidPlacements[p];
            wublinAllowed.AddTuple({ c.first, c.second });
        }
}

/*
    Parameters: int i The index of the wublin who is assigned overlap constraints.
                NoOverlap2DConstraint& wublinsNoShapeOverlapConstraint
                CpModelBuilder& wublinProblem The CP-SAT model of the wublin problem.
                std::vector<IntervalVar>& xOfShapes The interval size and location for the x axis of each wublin (represents the width of the wublin on the  map). Index 0 is for the 1st wublin in the wublin pool and so on.
                std::vector<IntervalVar>& yOfShapes The interval size and location for the y axis of each wublin (represents the height of the wublin on the  map). Index 0 is for the 1st wublin in the wublin pool and so on.
                const std::vector<IntVar>& wublinsXAxis The decision variables for the x axis of each wublin. Index 0 is for the 1st wublin in the wublin pool and so on.
                const std::vector<IntVar>& wublinsYAxis The decision variables for the y axis of each wublin. Index 0 is for the 1st wublin in the wublin pool and so on.
                const std::vector<Wublin>& wublinPool The pool of all wublins involved in the problem.
    Description: 
*/
void addToNoOverlapPool(int i, NoOverlap2DConstraint& wublinsNoShapeOverlapConstraint, CpModelBuilder& wublinProblem, std::vector<IntervalVar>& xOfShapes,
    std::vector<IntervalVar>& yOfShapes, const std::vector<IntVar>& wublinsXAxis, const std::vector<IntVar>& wublinsYAxis, const std::vector<Wublin>& wublinPool)
{
    xOfShapes.push_back(wublinProblem.NewIntervalVar(wublinsXAxis[i], wublinPool[i].getSize(), wublinsXAxis[i] + wublinPool[i].getSize())); // X axis shape
    yOfShapes.push_back(wublinProblem.NewIntervalVar(wublinsYAxis[i], wublinPool[i].getSize(), wublinsYAxis[i] + wublinPool[i].getSize())); // Y axis shape (when combined, makes the full shape)
    wublinsNoShapeOverlapConstraint.AddRectangle(xOfShapes[i], yOfShapes[i]); // Adds wublins spaces it takes up to the constraint of non overlap.
}


/*
    Parameters: int i The index of the wublin who is assigned negative polarity constraints.
                int hateRadius The radius under which a wublin must not contain it's negative polarity partner for a feasible solution.
                CpModelBuilder& wublinProblem The CP-SAT model of the wublin problem.
                const std::vector<Wublin>& wublinPool The pool of all wublins involved in the problem.
                const std::vector<IntVar>& wublinsXAxis The decision variables for the x axis of each wublin. Index 0 is for the 1st wublin in the wublin pool and so on.
                const std::vector<IntVar>& wublinsYAxis The decision variables for the y axis of each wublin. Index 0 is for the 1st wublin in the wublin pool and so on.
                std::vector<IntervalVar>& xOfShapes The interval size and location for the x axis of each wublin (represents the width of the wublin on the  map). Index 0 is for the 1st wublin in the wublin pool and so on.
                std::vector<IntervalVar>& yOfShapes The interval size and location for the y axis of each wublin (represents the height of the wublin on the  map). Index 0 is for the 1st wublin in the wublin pool and so on.
    Description: Adds to the ith wublin the constraint that said wublin must not have any of it's negative polarity counter parts in its hate radius.
*/
void addNegativePolPrevention(int i, int hateRadius, CpModelBuilder& wublinProblem, const std::vector<Wublin>& wublinPool,
    const std::vector<IntVar>& wublinsXAxis, const std::vector<IntVar>& wublinsYAxis, std::vector<IntervalVar>& xOfShapes, std::vector<IntervalVar>& yOfShapes)
{
    // Find all rarities of the hatedWublin
    std::vector<int> hatedWublinIndexes = indexesOfAllWublinsRarityAboveOrEqual(extractWublinNameWithoutRarity(wublinPool[i].getHates()), wublinPool); // Clever way to repurpose this function to get all negative polarity counterparts (removing rarity of ith wublin)

    if (hatedWublinIndexes.size() == 0) // If wublin has no negative polarity target, then we skip (i.e. wubbox or monoculus)
        return;

    auto wublinNegativePolarityConstraint = wublinProblem.AddNoOverlap2D();
    int currWublinSize = wublinPool[i].getSize() + (2 * hateRadius);
    IntervalVar currWublinHateRadiusX = wublinProblem.NewIntervalVar(wublinsXAxis[i] - hateRadius, currWublinSize, wublinsXAxis[i] - hateRadius + currWublinSize);
    IntervalVar currWublinHateRadiusY = wublinProblem.NewIntervalVar(wublinsYAxis[i] - hateRadius, currWublinSize, wublinsYAxis[i] - hateRadius + currWublinSize);
    wublinNegativePolarityConstraint.AddRectangle(currWublinHateRadiusX, currWublinHateRadiusY); // Adds the radius that the hatedWublin must be in to be considered hated (applying negative polarity)

    for (int h{ 0 }; h < hatedWublinIndexes.size(); h++)
        wublinNegativePolarityConstraint.AddRectangle(xOfShapes[hatedWublinIndexes[h]], yOfShapes[hatedWublinIndexes[h]]); //adds the hated/negative polarity source wublins physical space

}

/*
    Parameters: int targetI The index of the wublin who is assigned overlap constraints.
                int likeRadius The radius under which a wublin must contain at least one of it's positive polarity partner.
                CpModelBuilder& wublinProblem The CP-SAT model of the wublin problem.
                const std::vector<Wublin>& wublinPool The pool of all wublins involved in the problem.
                const std::vector<IntVar>& wublinsXAxis The decision variables for the x axis of each wublin. Index 0 is for the 1st wublin in the wublin pool and so on.
                const std::vector<IntVar>& wublinsYAxis The decision variables for the y axis of each wublin. Index 0 is for the 1st wublin in the wublin pool and so on.
    Description:
*/
void addPositivePolRequirement(int targetI, int likeRadius, CpModelBuilder& wublinProblem, const std::vector<Wublin>& wublinPool,
    const std::vector<IntVar>& wublinsXAxis, const std::vector<IntVar>& wublinsYAxis)
{
    std::string currWublinPolarityPartner = wublinPool[targetI].getLikes();

    std::vector<int> likedWublinIndexes = indexesOfAllWublinsRarityAboveOrEqual(currWublinPolarityPartner, wublinPool); //holds which wublin index references the liked wublin
    if (likedWublinIndexes.size() == 0) // skip if wublin does not have positive polarity (i.e. wubbox or monculus)
        return;

    LinearExpr upperLeftOfLikeRadiusX = wublinsXAxis[targetI] - likeRadius;
    LinearExpr upperLeftOfLikeRadiusY = wublinsYAxis[targetI] + (wublinPool[targetI].getSize() - 1) + likeRadius;
    LinearExpr lowerRightOfLikeRadiusX = wublinsXAxis[targetI] + (wublinPool[targetI].getSize() - 1) + likeRadius;
    LinearExpr lowerRightOfLikeRadiusY = wublinsYAxis[targetI] - likeRadius;


    std::vector<BoolVar> areWublinInPositivePolarityRadius;
    for (int likedWublinIndex : likedWublinIndexes)
    {
        // Because the placement decisions are on the bottom left, traversal goes right and up in this nested for loop
        LinearExpr upperLeftOfDesiredWublinX = wublinsXAxis[likedWublinIndex]; // desired wublin is the one that the ith wublin requires to be in proximity in order to achieve positive polarity
        LinearExpr upperLeftOfDesiredWublinY = wublinsYAxis[likedWublinIndex] + wublinPool[likedWublinIndex].getSize() - 1;
        LinearExpr lowerRightOfDesiredWublinX = wublinsXAxis[likedWublinIndex] + wublinPool[likedWublinIndex].getSize() - 1; // desired wublin is the one that the ith wublin requires to be in proximity in order to achieve positive polarity
        LinearExpr lowerRightOfDesiredWublinY = wublinsYAxis[likedWublinIndex];

        // At least 1 of the rarities above or = the wublins current rarity must be in postive polarity radius to satisfy demand for positive polarity
        BoolVar isInRadius = wublinProblem.NewBoolVar().WithName("is " + wublinPool[likedWublinIndex].getName() + " in positive polarity radius of " + wublinPool[targetI].getName());
        wublinProblem.AddGreaterOrEqual(lowerRightOfLikeRadiusX, upperLeftOfDesiredWublinX).OnlyEnforceIf(isInRadius); // If need be, can implement that negatiion with .AddLess().OnlyEnforceIf(~isInRadius))
        wublinProblem.AddGreaterOrEqual(lowerRightOfDesiredWublinX, upperLeftOfLikeRadiusX).OnlyEnforceIf(isInRadius);
        wublinProblem.AddGreaterOrEqual(upperLeftOfLikeRadiusY, lowerRightOfDesiredWublinY).OnlyEnforceIf(isInRadius);
        wublinProblem.AddGreaterOrEqual(upperLeftOfDesiredWublinY, lowerRightOfLikeRadiusY).OnlyEnforceIf(isInRadius);
        areWublinInPositivePolarityRadius.push_back(isInRadius);
    }
    wublinProblem.AddBoolOr(areWublinInPositivePolarityRadius);
}

/*
    Parameters: int likeRadius The radius under which a wublin must contain at least one of it's positive polarity partner.
                int hateRadius The radius under which a wublin must not contain it's negative polarity partner for a feasible solution.
                const std::map<Coordinate, std::string>& wublinMapCoordPairs The map representation of the my singing monsters island (in my use case, wublin island).
                const std::vector<Wublin>& wublinPool The pool of all wublins involved in the problem.
                const std::vector<std::vector<char>>& wublinMapArr The entire 2d representation of the my singing monsters map.
    Description: Uses Google's CP-SAT solver to find maximum polarity solutions to the wublin problem on wublin island in my singing monsters for a specified like radius and hate radius.
*/
json findLayouts(int likeRadius, int hateRadius, const std::map<Coordinate, std::string>& wublinMapCoordPairs, const std::vector<Wublin>& wublinPool, const std::vector<std::vector<char>>& wublinMapArr) 
{
    // allowed groupings initializations + general problem setup
    CpModelBuilder wublinProblem; // model of the wublin PROBLEM
    const Domain xAxisRange(0, wublinMapArr[0].size());
    const Domain yAxisRange(0, wublinMapArr.size());
    std::vector<IntVar> wublinsXAxis; //ith index represents the ith wublin's x axis 
    std::vector<IntVar> wublinsYAxis;
    for (int i{ 0 }; i < wublinPool.size(); i++)
    {
        IntVar xAxis = wublinProblem.NewIntVar(xAxisRange).WithName(wublinPool[i].getName() + "'s x coordinate");
        IntVar yAxis = wublinProblem.NewIntVar(yAxisRange).WithName(wublinPool[i].getName() + "'s y coordinate");
        wublinsXAxis.push_back(xAxis);
        wublinsYAxis.push_back(yAxis);
    }

    std::vector<Coordinate> size2ValidPlacements = calcValidPlacements(2, wublinMapCoordPairs);
    std::vector<Coordinate> size3ValidPlacements = calcValidPlacements(3, wublinMapCoordPairs);
    std::vector<Coordinate> size4ValidPlacements = calcValidPlacements(4, wublinMapCoordPairs);

    // Overlap prevention + negative polarity initializations
    NoOverlap2DConstraint wublinsNoShapeOverlapConstraint = wublinProblem.AddNoOverlap2D();
    std::vector<IntervalVar> xOfShapes;
    std::vector<IntervalVar> yOfShapes;

    // placement constraints
    for (int i{ 0 }; i < wublinPool.size(); i++)
    {
        // 1. allowed groupings (avoids placing outside of map bounds)
        addValidPlacements(i, wublinProblem, wublinsXAxis, wublinsYAxis, wublinPool, size2ValidPlacements, size3ValidPlacements, size4ValidPlacements);
        // 2. Overlap prevention constraints
        addToNoOverlapPool(i, wublinsNoShapeOverlapConstraint, wublinProblem, xOfShapes, yOfShapes, wublinsXAxis, wublinsYAxis, wublinPool);
    }

    // wublin relationship constraints
    for (int i{ 0 }; i < wublinPool.size(); i++)
    {
        // 3. Negative polarity prevention constraints
        addNegativePolPrevention(i, hateRadius, wublinProblem, wublinPool, wublinsXAxis, wublinsYAxis, xOfShapes, yOfShapes);
        // 4. Positive polarity requirement constraints
        addPositivePolRequirement(i, likeRadius, wublinProblem, wublinPool, wublinsXAxis, wublinsYAxis);
    }
    std::cout << "Var count: " << wublinProblem.Proto().variables_size() << std::endl << "constraint count: " << wublinProblem.Proto().constraints_size() << std::endl;

    // Solver params + running
    std::cout << "Started solving!" << std::endl;
    Model model; // model for the SOLVER

    json jsonifiedAllSolutions = json::array();
    model.Add(NewFeasibleSolutionObserver([&](const CpSolverResponse& result)
        { // This logs ALL the feasible solutions the solver comes across
            std::vector<Coordinate> solution;
            // TODO: Add here how I want to log/extract the solutions
            std::cout << "Wublin solution:" << std::endl << "Finished in " << result.wall_time() << " seconds" << std::endl;
            for (int i{ 0 }; i < wublinPool.size(); i++)
            {
                // conversion needed as solver was done in terms of (x,y) coords from the bottom left, arrays are actually in terms of (y,x) from the upper left
                Coordinate solCoord = Coordinate(SolutionIntegerValue(result, wublinsXAxis[i]), SolutionIntegerValue(result, wublinsYAxis[i]));
                solution.push_back(graphCoordToArrCoord(solCoord, wublinMapArr));
            }
            jsonifiedAllSolutions.push_back({ {"ID", calculateLayoutID(solution)}, {"Solution", solution} });


        }));
    SatParameters params;
    params.set_max_time_in_seconds(15);
    params.set_enumerate_all_solutions(true);
    model.Add(NewSatParameters(params));
    const CpSolverResponse result = SolveCpModel(wublinProblem.Build(), &model); // solves problem and stores result
    return jsonifiedAllSolutions;
}

/*
    Parameters: std::vector<std::vector<char>>& wublinMapArrForm A 2D array representation of a my singing monsters island, 
                with '0's denoting available squares and every other symbols being nonexistent space.
    Description: Converts from array representation of a my singing monsters island to a coordinate based map. Coordinates are made with the bottom left being (0,0). 
                 Going right increases the x and up increases the y.
*/
std::map<Coordinate, std::string> arrMapToCoordPairMap(std::vector<std::vector<char>>& wublinMapArrForm)
{
    std::map<Coordinate, std::string> wublinMap;
    int xVal{ 0 }, yVal{ 0 };

    for (int r{ 29 }; r >= 0; r--) // y axis
    {
        for (int c{ 0 }; c < (wublinMapArrForm[0].size()); c++) // x axis
        {
            if (wublinMapArrForm[r][c] == '0')
                wublinMap[Coordinate(xVal, yVal)] = "Empty";
            xVal++;
        }
        xVal = 0;
        yVal++;
    }

    return wublinMap;
}

//NOTE TO SELF: Wubbox does not have a polarity system (along with monculus). The current version saves the upper stage of wublin island to exclusively include the wubbox and monculus.
int main()
{
    /*
    Like and hate radius by polarity amplifier lvl: (the user's wublin island "level" effects polarity behavior)
        level 0; Like radius = 2, Hate radius = 2 (includes diagonals)
        level 1: Like radius = 3, Hate radius = 2
        level 2: Like radius = 3, Hate radius = 1
        level 3: Like radius = 3, Hate radius = 0
        level 4: Unknown currently (likely infinite like radius)
     */
    int likeRadius{ 2 }; //lvl 0 radius
    int hateRadius{ 2 };

    //Map is traversed via and X and Y axis systen. (shown in a image I made: https://imgur.com/a/SoHMJGK (made with help from an outline on the msm wiki))

   // wublinMap is used to assist in converting the array version of the map into a map data structure, so that the problem can be solved in terms of coordinate pairs
    std::vector<std::vector<char>> wublinMapArr = { // version excluding the upper platform (as its been proven that wubbox takes up most of the space of the upper platforms
    {'!', '!', '!', '!', '!', '!', '!', '!', '!', '!', '!', '!', '!', '!', '!', '!', '!', '!', '!', '!', '!', '!', '!', '!', '!', '!', '!', '!', '!', '!'},
    {'!', '!', '!', '!', '!', '!', '!', '!', '!', '!', '!', '!', '!', '!', '!', '!', '!', '!', '!', '!', '!', '!', '!', '!', '!', '!', '!', '!', '!', '!'},
    {'!', '!', '!', '!', '!', '!', '!', '!', '!', '!', '!', '!', '!', '!', '!', '!', '!', '!', '!', '!', '!', '!', '!', '!', '!', '!', '!', '!', '!', '!'},
    {'!', '!', '!', '!', '!', '!', '!', '!', '!', '!', '!', '!', '!', '!', '!', '!', '!', '!', '!', '!', '!', '!', '!', '!', '!', '!', '!', '!', '!', '!'},
    {'!', '!', '!', '!', '!', '!', '!', '!', '!', '!', '!', '!', '!', '!', '!', '!', '!', '!', '!', '!', '!', '!', '!', '!', '!', '!', '!', '!', '!', '!'},
    {'!', '!', '!', '!', '!', '!', '!', '!', '!', '!', '!', '!', '!', '!', '!', '!', '!', '!', '!', '!', '!', '!', '!', '!', '!', '!', '!', '!', '!', '!'},
    {'!', '!', '!', '!', '!', '!', '!', '!', '!', '!', '!', '!', '!', '!', '!', '!', '!', '!', '!', '!', '!', '!', '!', '!', '!', '!', '!', '!', '!', '!'},
    {'!', '!', '!', '!', '!', '!', '!', '!', '!', '!', '0', '0', '0', '0', '0', '0', '!', '!', '!', '!', '!', '!', '!', '!', '!', '!', '!', '!', '!', '!'},
    {'!', '!', '!', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '!', '!', '!', '!', '!', '!', '!', '!', '!', '!', '!', '!', '!', '!'},
    {'!', '!', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '!', '!', '!', '!', '!', '!', '!', '!', '!', '!', '!', '!', '!', '!'},
    {'!', '!', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '!', '!', '!', '!', '!', '!', '!', '!', '!', '!', '!', '!', '!', '!'},
    {'!', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '!', '!', '!', '!', '!', '!', '!', '!', '!', '!', '!', '!', '!', '!'},
    {'0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '!', '!', '!', '!', '!', '!', '!', '!', '!', '!', '!', '!', '!', '!'},
    {'0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '!', '!', '!', '!', '!', '!', '!', '!', '!', '!', '!', '!', '!'},
    {'0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '!', '!', '!', '!', '!', '!', '!'},
    {'0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '!', '!', '!', '!', '!', '!', '!'},
    {'0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '!', '!', '!', '!', '!', '!', '!'},
    {'0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '!', '!', '!', '!', '!', '!', '!'},
    {'0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '!', '!', '!', '!', '!', '!', '!'},
    {'0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '!', '!', '!', '!', '!', '!', '!'},
    {'!', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '!', '!', '!', '!', '!', '!', '!', '!'},
    {'!', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '!', '!', '!', '!', '!', '!', '!', '!'},
    {'!', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '!', '!', '!', '!', '!', '!', '!', '!'},
    {'!', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '!', '!', '!', '!', '!', '!', '!', '!'},
    {'!', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '!', '!', '!', '!', '!', '!', '!', '!'},
    {'!', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '!', '!', '!', '!', '!', '!', '!', '!'},
    {'!', '!', '!', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '!', '!', '!', '!', '!', '!', '!', '!'},
    {'!', '!', '!', '!', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '!', '!', '!', '!', '!', '!', '!', '!', '!'},
    {'!', '!', '!', '!', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '!', '!', '!', '!', '!', '!', '!', '!', '!', '!', '!'},
    {'!', '!', '!', '!', '!', '!', '!', '!', '!', '!', '0', '0', '0', '0', '0', '0', '0', '0', '!', '!', '!', '!', '!', '!', '!', '!', '!', '!', '!', '!'}
    };

    /*
        std::vector<std::vector<char>> wublinMapArr= {
        {'!', '!', '!', '!', '!', '!', '!', '!', '!', '!', '!', '!', '0', '0', '0', '0', '0', '!', '!', '!', '!', '!', '!', '!', '!', '!', '!', '!', '!', '!'},
        {'!', '!', '!', '!', '!', '!', '!', '!', '!', '!', '!', '!', '0', '0', '0', '0', '0', '!', '!', '!', '!', '!', '!', '!', '!', '!', '!', '!', '!', '!'},
        {'!', '!', '!', '!', '!', '!', '!', '!', '!', '!', '!', '!', '0', '0', '0', '0', '0', '!', '!', '!', '!', '!', '!', '!', '!', '!', '!', '!', '!', '!'},
        {'!', '!', '!', '!', '!', '!', '!', '!', '!', '!', '!', '!', '!', '0', '0', '0', '0', '!', '!', '!', '!', '!', '!', '!', '!', '!', '!', '!', '!', '!'},
        {'!', '!', '!', '!', '!', '!', '!', '!', '!', '!', '!', '!', '!', '!', '0', '0', '!', '!', '!', '!', '0', '0', '!', '!', '!', '!', '!', '!', '!', '!'},
        {'!', '!', '!', '!', '!', '!', '!', '!', '!', '!', '!', '!', '!', '!', '!', '!', '!', '!', '!', '0', '0', '0', '0', '0', '0', '!', '!', '!', '!', '!'},
        {'!', '!', '!', '!', '!', '!', '!', '!', '!', '!', '!', '!', '!', '!', '!', '!', '!', '!', '!', '0', '0', '0', '0', '0', '0', '!', '!', '!', '!', '!'},
        {'!', '!', '!', '!', '!', '!', '!', '!', '!', '!', '0', '0', '0', '0', '0', '0', '!', '!', '!', '0', '0', '0', '0', '0', '0', '!', '!', '!', '!', '!'},
        {'!', '!', '!', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '!', '!', '!', '0', '0', '0', '0', '0', '0', '0', '!', '!', '!', '!'},
        {'!', '!', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '!', '!', '!', '!', '0', '0', '0', '0', '0', '0', '!', '!', '!', '!'},
        {'!', '!', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '!', '!', '!', '!', '!', '0', '0', '0', '0', '!', '!', '!', '!', '!'},
        {'!', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '!', '!', '!', '!', '!', '!', '!', '!', '!', '!', '!', '!', '!', '!'},
        {'0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '!', '!', '!', '!', '!', '!', '!', '!', '!', '!', '!', '!', '!', '!'},
        {'0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '!', '!', '!', '!', '!', '!', '!', '!', '!', '0', '0', '0', '0'},
        {'0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '!', '!', '0', '0', '0', '0', '0'},
        {'0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '!', '!', '0', '0', '0', '0', '0'},
        {'0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '!', '!', '!', '0', '0', '0', '0'},
        {'0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '!', '!', '!', '!', '0', '0', '0'},
        {'0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '!', '!', '!', '!', '!', '!', '!'},
        {'0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '!', '!', '!', '!', '!', '!', '!'},
        {'!', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '!', '!', '!', '!', '!', '!', '!', '!'},
        {'!', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '!', '!', '!', '!', '!', '!', '!', '!'},
        {'!', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '!', '!', '!', '!', '!', '!', '!', '!'},
        {'!', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '!', '!', '!', '!', '!', '!', '!', '!'},
        {'!', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '!', '!', '!', '!', '!', '!', '!', '!'},
        {'!', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '!', '!', '!', '!', '!', '!', '!', '!'},
        {'!', '!', '!', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '!', '!', '!', '!', '!', '!', '!', '!'},
        {'!', '!', '!', '!', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '!', '!', '!', '!', '!', '!', '!', '!', '!'},
        {'!', '!', '!', '!', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0', '!', '!', '!', '!', '!', '!', '!', '!', '!', '!', '!'},
        {'!', '!', '!', '!', '!', '!', '!', '!', '!', '!', '0', '0', '0', '0', '0', '0', '0', '0', '!', '!', '!', '!', '!', '!', '!', '!', '!', '!', '!', '!'}
        };
    */

    std::vector<Wublin> wublinPool = { //All you have to do to add a Wublin to the algorithm is to add the Wublin and their characteristics here, if you want multiples of a wublin, change the count
        //Common Wublins
        //              Name:           size:  Likes:             Hates:     
                {Wublin("Brump",            2, "Fleechwurm",     "Blipsqueak")},
                {Wublin("Zynth",            2, "Gheegur",        "Astropod")},
                {Wublin("Zuuker",           2, "Maulch",         "Screemu")},
                {Wublin("Blipsqueak",       2, "Screemu",        "Tympa")},
                {Wublin("Bona-Petite",      3, "Zuuker",         "Creepuscule")},
                {Wublin("Poewk",            3,"Brump",           "Bona-Petite")},
                {Wublin("Screemu",          2,"Creepuscule",     "Pixolotl")},
                {Wublin("Tympa",            2,"Poewk",           "Thwok")},
                {Wublin("Creepuscule",      3,"Whajje",          "Gheegur")},
                {Wublin("Whajje",           2,"Dwumrohl",        "Zynth")},
                {Wublin("Astropod",         2,"Bona-Petite",     "Brump")},
                {Wublin("Pixolotl",         2,"Scargo",          "Whajje")},
                {Wublin("Thwok",            2,"Dermit",          "Zuuker")},
                {Wublin("Dwumrohl",         3,"Astropod",        "Fleechwurm")},
                {Wublin("Scargo",           3,"Blipsqueak",      "Maulch")},
                {Wublin("Fleechwurm",       3,"Pixolotl",        "Dwumrohl")},
                {Wublin("Maulch",           3,"Thwok",           "Poewk")},
                {Wublin("Dermit",           3,"Zynth",           "Scargo")},
                {Wublin("Gheegur",          3,"Tympa",           "Dermit")},
                //{Wublin("Monculus",         2,"None",            "None" )}, //This is an edge case
                //{Wublin("Wubbox",           4,"None",            "None" )},
        //Rare Wublins
        //              Name:           size:  Likes:             Hates:        
                {Wublin("Rare Brump",       2,"Rare Fleechwurm", "Rare Blipsqueak")},
                {Wublin("Rare Zynth",       2,"Rare Gheegur",    "Rare Astropod")},
                {Wublin("Rare Zuuker",      2,"Rare Maulch",     "Rare Screemu")},
                {Wublin("Rare Blipsqueak",  2,"Rare Screemu",    "Rare Tympa")},
                {Wublin("Rare Bona-Petite", 3,"Rare Zuuker",     "Rare Creepuscule")},
                {Wublin("Rare Poewk",       3,"Rare Brump",      "Rare Bona-Petite")},
                {Wublin("Rare Screemu",     2,"Rare Creepuscule","Rare Pixolotl")},
                {Wublin("Rare Tympa",       2,"Rare Poewk",      "Rare Thwok")},
                {Wublin("Rare Creepuscule", 3,"Rare Whajje",     "Rare Gheegur")},
                {Wublin("Rare Whajje",      2,"Rare Dwumrohl",   "Rare Zynth")},
                {Wublin("Rare Astropod",    2,"Rare Bona-Petite","Rare Brump")},
                {Wublin("Rare Pixolotl",    2,"Rare Scargo",     "Rare Whajje")},
                {Wublin("Rare Thwok",       2,"Rare Dermit",     "Rare Zuuker")},
                {Wublin("Rare Dwumrohl",    3,"Rare Astropod",   "Rare Fleechwurm")},
                {Wublin("Rare Scargo",      3,"Rare Blipsqueak", "Rare Maulch")},
                {Wublin("Rare Fleechwurm",  3,"Rare Pixolotl",   "Rare Dwumrohl")},
                {Wublin("Rare Maulch",      3,"Rare Thwok",      "Rare Poewk")},
                {Wublin("Rare Dermit",      3,"Rare Zynth",      "Rare Scargo")},
                {Wublin("Rare Gheegur",     3,"Rare Tympa",      "Rare Dermit")},
                //{Wublin("Rare Monculus",    2,"None",            "None" )}, //This is an edge case
                //{Wublin("Rare Wubbox",      4,"None",            "None" )},
        //Epic Wublins (Not all of these are officially released yet).
        //              Name:            size: Likes:            Hates:          
                {Wublin("Epic Brump",       2,"Epic Fleechwurm", "Epic Blipsqueak")},
                {Wublin("Epic Zynth",       2,"Epic Gheegur",    "Epic Astropod")},
                {Wublin("Epic Zuuker",      2,"Epic Maulch",     "Epic Screemu")},
                {Wublin("Epic Blipsqueak",  2,"Epic Screemu",    "Epic Tympa")},
                {Wublin("Epic Bona-Petite", 3,"Epic Zuuker",     "Epic Creepuscule")},
                {Wublin("Epic Poewk",       3,"Epic Brump",      "Epic Bona-Petite")},
                {Wublin("Epic Screemu",     2,"Epic Creepuscule","Epic Pixolotl")}, // Unreleased as of 7/25/26
                {Wublin("Epic Tympa",       2,"Epic Poewk",      "Epic Thwok")},
                {Wublin("Epic Creepuscule", 3,"Epic Whajje",     "Epic Gheegur")}, // Unreleased as of 7/25/26
                {Wublin("Epic Whajje",      2,"Epic Dwumrohl",   "Epic Zynth")}, // Unreleased as of 7/25/26
                {Wublin("Epic Astropod",    2,"Epic Bona-Petite","Epic Brump")}, // Unreleased as of 7/25/26
                {Wublin("Epic Pixolotl",    2,"Epic Scargo",     "Epic Whajje")}, // Unreleased as of 7/25/26
                {Wublin("Epic Thwok",       2,"Epic Dermit",     "Epic Zuuker")},
                {Wublin("Epic Dwumrohl",    3,"Epic Astropod",   "Epic Fleechwurm")},
                {Wublin("Epic Scargo",      3,"Epic Blipsqueak", "Epic Maulch")}, // Unreleased as of 7/25/26
                {Wublin("Epic Fleechwurm",  3,"Epic Pixolotl",   "Epic Dwumrohl")},
                {Wublin("Epic Maulch",      3,"Epic Thwok",      "Epic Poewk")}, // Unreleased as of 7/25/26
                {Wublin("Epic Dermit",      3,"Epic Zynth",      "Epic Scargo")},
                {Wublin("Epic Gheegur",     3,"Epic Tympa",      "Epic Dermit")},
                //{Wublin("Epic Wubbox",      4,"None",            "None" )},
                //{Wublin("Epic Monculus",    2,"None",            "None" )}, //This is an edge case (along with wubbox)
    };

    for (int r{ 0 }; r < 30; r++)
    {
        for (int c{ 0 }; c < 30; c++)
            std::cout << wublinMapArr[r][c] << " ";
        std::cout << '\n';
    }

    std::map<Coordinate, std::string> wublinMapCoordPairs = arrMapToCoordPairMap(wublinMapArr);

    json sols = findLayouts(likeRadius, hateRadius, wublinMapCoordPairs, wublinPool, wublinMapArr); // will be converted to a vector<vector<Coordinate>>
    std::ofstream jsonAnswers{ "wublinSolutions.json" };
    jsonAnswers << std::setw(4) << sols;

    std::cout << "DONE\n";
   
}

// SOLUTIONS DECISIONS REPRESENT THE BOTTOM LEFT PLACEMENT OF THE WUBLIN
/* NEW BEST GENERATED SOLUTION, 10 common TYMPAS (12 total)
* https://imgur.com/a/Qdn6Bsq <- Evidence that layout is feasible 
Var count: 283
constraint count: 1063
Started solving!
Wublin solution:
Finished in 15981.9 seconds
Brump = (21,14) x
Zynth = (16,0) x
Zuuker = (11,7) x
Blipsqueak = (6,6) x
Bona-Petite = (13,3) x
Poewk = (5,19) x
Screemu = (0,16) x
Tympa = (17,14) x
Creepuscule = (5,12) x
Whajje = (0,10) x
Astropod = (4,4) x
Pixolotl = (16,7) x
Thwok = (16,2) x
Dwumrohl = (13,20) x
Scargo = (4,1) x
Fleechwurm = (20,11) x
Maulch = (10,0) x
Dermit = (8,12) x
Gheegur = (13,17) x
Tympa = (2,16) x
Tympa = (18,12) x
Tympa = (19,14) x
Tympa = (20,9) x
Tympa = (8,20) x
Tympa = (4,16) x
Tympa = (14,12) x
Tympa = (15,10) x
Tympa = (8,18) x
Rare Brump = (6,15) X
Rare Zynth = (11,5) X
Rare Zuuker = (16,12) X
Rare Blipsqueak = (0,12) X
Rare Bona-Petite = (14,14) X
Rare Poewk = (10,19) X
Rare Screemu = (4,8) X
Rare Tympa = (18,7) X
Rare Creepuscule = (2,18) X
Rare Whajje = (0,14) X
Rare Astropod = (11,17) X
Rare Pixolotl = (6,17) X
Rare Thwok = (11,3) X
Rare Dwumrohl = (1,4) X
Rare Scargo = (2,13) X
Rare Fleechwurm = (8,15) X
Rare Maulch = (11,14) X
Rare Dermit = (13,0) X
Rare Gheegur = (19,4) X
Epic Brump = (20,7) X
Epic Zynth = (11,9) X
Epic Zuuker = (6,4) X
Epic Blipsqueak = (9,10) X
Epic Bona-Petite = (7,1) X
Epic Poewk = (17,9) X
Epic Screemu = (5,10) X
Epic Tympa = (13,9) X
Epic Creepuscule = (1,7) X
Epic Whajje = (6,8) X
Epic Astropod = (4,6) X
Epic Pixolotl = (18,2) X
Epic Thwok = (7,10) X
Epic Dwumrohl = (2,10) X
Epic Scargo = (13,6) X
Epic Fleechwurm = (16,4) X
Epic Maulch = (8,7) X
Epic Dermit = (11,11) X
Epic Gheegur = (8,4) X
DONE!
*/