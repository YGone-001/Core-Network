import {
  fetchCollection,
  fetchDocument,
  createDocument,
  updateDocument,
  deleteDocument
} from './actions'

export const MODEL = 'ocs_tariff_plans';
export const URL = '/OcsTariffPlan';

export const fetchOcsTariffPlans = (params = {}) => {
  return fetchCollection(MODEL, URL, params, { idProperty: 'plan_id' });
}

export const fetchOcsTariffPlan = (planId, params = {}) => {
  return fetchDocument(MODEL, planId, `${URL}/${planId}`, params, { idProperty: 'plan_id' });
}

export const createOcsTariffPlan = (params = {}, data = {}) => {
  return createDocument(MODEL, URL, params, data, { idProperty: 'plan_id' });
}

export const updateOcsTariffPlan = (planId, params = {}, data = {}) => {
  return updateDocument(MODEL, planId, `${URL}/${planId}`, params, data, { idProperty: 'plan_id' });
}

export const deleteOcsTariffPlan = (planId, params = {}) => {
  return deleteDocument(MODEL, planId, `${URL}/${planId}`, params, { idProperty: 'plan_id' });
}
