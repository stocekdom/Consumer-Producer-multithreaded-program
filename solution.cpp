#include <cstring>
#include <cmath>
#include <iostream>
#include <iomanip>
#include <algorithm>
#include <utility>
#include <vector>
#include <array>
#include <set>
#include <list>
#include <map>
#include <unordered_set>
#include <unordered_map>
#include <queue>
#include <stack>
#include <memory>
#include <thread>
#include <mutex>
#include <atomic>
#include <stdexcept>
#include <condition_variable>
#include "progtest_solver.h"
#include "sample_tester.h"

using namespace std;

//-------------------------------------------------------------------------------------------------------------------------------------------------------------

// Structures  ============================================================================================================

struct CompanyManager
{
   public:

      explicit CompanyManager( ACompany c ) : company( std::move( c ) ), active( true )
      {
      }

      ACompany company;
      atomic_bool active;
      queue<AProblemPack> companyPacks;
};

struct ProgramManager
{
   public:

      atomic_int activeWorkers;
      atomic_int activeReceivers;
      condition_variable solvedProblem;
      condition_variable newTask;
      mutex problemsMutex;
      mutex solversMutex;
      queue<AProblemPack> globalProblems;
      AProgtestSolver countSolver;
      AProgtestSolver triagSolver;
};


// Thread functions ========================================================================================================

void receiverThFunction( const shared_ptr<CompanyManager>& currentCompany, const shared_ptr<ProgramManager>& manager )
{
   AProblemPack package;

   while( true )
   {
      package = currentCompany->company->waitForPack();

      if( package == nullptr )
      {
         break;
      }

      // Critical section
      unique_lock<mutex> problemsLock( manager->problemsMutex );
      currentCompany->companyPacks.push( package );
      manager->globalProblems.push( package );
      problemsLock.unlock();
      //==================================

      manager->newTask.notify_one();
   }

   currentCompany->active = false;

   // Wake up all working threads if no more packages will be received
   if( --manager->activeReceivers <= 0 )
   {
      manager->newTask.notify_all();
   }
}

bool canSend( const AProblemPack& pack )
{
   return all_of( pack->m_ProblemsMin.begin(), pack->m_ProblemsMin.end(),
                  []( const auto& p ) { return p->m_TriangMin != 0; } )
          &&
          all_of( pack->m_ProblemsCnt.begin(), pack->m_ProblemsCnt.end(),
                  []( const auto& p ) { return p->m_TriangCnt != 0; } );
}

void senderThFunction( const shared_ptr<CompanyManager>& currentCompany, const shared_ptr<ProgramManager>& manager )
{
   unique_lock<mutex> problemsLock( manager->problemsMutex );

   while( true )
   {
      manager->solvedProblem.wait( problemsLock );

      while( !currentCompany->companyPacks.empty() )
      {
         AProblemPack currentPackage = currentCompany->companyPacks.front();

         if( canSend( currentPackage ) )
         {
            currentCompany->companyPacks.pop();
            problemsLock.unlock();
            currentCompany->company->solvedPack( currentPackage );
            problemsLock.lock();
         }
         else
         {
            break;
         }
      }

      // End if we processed all packages and no more can be received
      if( currentCompany->companyPacks.empty() && !currentCompany->active )
      {
         break;
      }
   }
}

AProblemPack getPackage( const shared_ptr<ProgramManager>& manager )
{
   unique_lock<mutex> problemsLock( manager->problemsMutex );

   while( manager->globalProblems.empty() && manager->activeReceivers > 0 )
   {
      manager->newTask.wait( problemsLock );
   }

   // No more packs will ever be available
   if( manager->globalProblems.empty() && manager->activeReceivers <= 0 )
   {
      return nullptr;
   }

   AProblemPack pack = manager->globalProblems.front();
   manager->globalProblems.pop();
   problemsLock.unlock();
   return pack;
}

// Calls solve method on the toSolve solver and replaces it with newSolver.
void updateAndSolve( condition_variable& solvedProblem, unique_lock<mutex>& solversLock, AProgtestSolver& toSolve, const AProgtestSolver& newSolver )
{
   solversLock.unlock();
   toSolve->solve();

   if( newSolver != nullptr && !newSolver->hasFreeCapacity() )
      throw std::logic_error( "Solvers capacity exceeded" );

   toSolve = newSolver;
   solvedProblem.notify_all();
   solversLock.lock();
}

void workerThFunction( const shared_ptr<ProgramManager>& manager )
{
   while( true )
   {
      AProblemPack pack = getPackage( manager );

      if( pack == nullptr )
      {
         break;
      }

      auto minIt = pack->m_ProblemsMin.begin();
      auto cntIt = pack->m_ProblemsCnt.begin();
      unique_lock<mutex> solversLock( manager->solversMutex );

      while( minIt != pack->m_ProblemsMin.end() || cntIt != pack->m_ProblemsCnt.end() )
      {
         if( minIt != pack->m_ProblemsMin.end() && manager->triagSolver->hasFreeCapacity() )
         {
            manager->triagSolver->addPolygon( *minIt );
            ++minIt;

            if( !manager->triagSolver->hasFreeCapacity() )
            {
               updateAndSolve( manager->solvedProblem, solversLock, manager->triagSolver, createProgtestMinSolver() );
            }
         }

         if( cntIt != pack->m_ProblemsCnt.end() && manager->countSolver->hasFreeCapacity() )
         {
            manager->countSolver->addPolygon( *cntIt );
            ++cntIt;

            if( !manager->countSolver->hasFreeCapacity() )
            {
               updateAndSolve( manager->solvedProblem, solversLock, manager->countSolver, createProgtestCntSolver() );
            }
         }
      }
   }

   // After all working threads reach this place start solving rest of the solvers. Simple barrier
   unique_lock<mutex> solversLock( manager->solversMutex );

   if( --manager->activeWorkers <= 0 )
   {
      manager->newTask.notify_all();
   }
   else
   {
      manager->newTask.wait( solversLock );
   }

   if( manager->triagSolver != nullptr )
   {
      updateAndSolve( manager->solvedProblem, solversLock, manager->triagSolver, nullptr );
   }

   if( manager->countSolver != nullptr )
   {
      updateAndSolve( manager->solvedProblem, solversLock, manager->countSolver, nullptr );
   }
}

// Main class =========================================================================================================================

class COptimizer
{
   public:

      COptimizer()
      {
         mainManager = std::make_shared<ProgramManager>();
      }

      void start( int threadCount )
      {
         mainManager->activeWorkers = threadCount;
         // Initialize first solvers
         mainManager->triagSolver = createProgtestMinSolver();
         mainManager->countSolver = createProgtestCntSolver();

         // Company communication threads
         for( auto& company: companies )
         {
            receiverThreads.emplace_back( senderThFunction, company, mainManager );
            senderThreads.emplace_back( receiverThFunction, company, mainManager );
         }

         for( int i = 0; i < threadCount; ++i )
         {
            workers.emplace_back( workerThFunction, mainManager );
         }
      }

      void stop()
      {
         for( auto& th: receiverThreads )
         {
            th.join();
         }

         for( auto& th: workers )
         {
            th.join();
         }

         for( auto& th: senderThreads )
         {
            th.join();
         }
      }

      void addCompany( const ACompany& company )
      {
         companies.push_back( make_shared<CompanyManager>( company ) );
         ++mainManager->activeReceivers;
      }

   private:

      shared_ptr<ProgramManager> mainManager;
      vector<shared_ptr<CompanyManager>> companies;
      vector<thread> workers;
      vector<thread> senderThreads;
      vector<thread> receiverThreads;
};

//-------------------------------------------------------------------------------------------------------------------------------------------------------------
int main()
{
   COptimizer optimizer;
   ACompanyTest company = std::make_shared<CCompanyTest>();
   ACompanyTest company1 = std::make_shared<CCompanyTest>();
   ACompanyTest company2 = std::make_shared<CCompanyTest>();

   optimizer.addCompany( company );
   optimizer.addCompany( company1 );
   optimizer.addCompany( company2 );

   optimizer.start( 2 );
   optimizer.stop();

   if( !company->allProcessed() )
      throw std::logic_error( "Company0 (some) problems were not correctly processsed" );

   if( !company1->allProcessed() )
      throw std::logic_error( "Company1 (some) problems were not correctly processsed" );

   if( !company2->allProcessed() )
      throw std::logic_error( "Company2 (some) problems were not correctly processsed" );

   cout << "Success" << endl;
}
