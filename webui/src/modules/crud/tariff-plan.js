import {
  fetchCollection,
  fetchDocument,
  createDocument,
  updateDocument,
  deleteDocument
} from './actions'

export const MODEL = 'ocs_tariff_plans';
export const URL = '/TariffPlan';

export const fetchTariffPlans = (params = {}) => {
  return fetchCollection(MODEL, URL, params, { idProperty: 'plan_id' });
}

export const fetchTariffPlan = (planId, params = {}) => {
  return fetchDocument(MODEL, planId, `${URL}/${planId}`, params, { idProperty: 'plan_id' });
}

export const createTariffPlan = (params = {}, data = {}) => {
  return createDocument(MODEL, URL, params, data, { idProperty: 'plan_id' });
}

export const updateTariffPlan = (planId, params = {}, data = {}) => {
  return updateDocument(MODEL, planId, `${URL}/${planId}`, params, data, { idProperty: 'plan_id' });
}

export const deleteTariffPlan = (planId, params = {}) => {
  return deleteDocument(MODEL, planId, `${URL}/${planId}`, params, { idProperty: 'plan_id' });
}
